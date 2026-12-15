#include "tph_driver.h"
#include <driver/aon_rtc.h>
#include "motor_sdk_driver.h"
#include <stdio.h>
#include "modules/pm.h"
#include "../../../../bluetooth/dm_gatt_server/ap/app_bluetooth/gatt/printer/printer_nozzle_table.h"

#include <stdlib.h>
#include <string.h>

#define TPH_LOGI(...) printf("[TPH_INFO] " __VA_ARGS__)
#define TPH_LOGE(...) printf("[TPH_ERR]  " __VA_ARGS__)
__IRAM_SEC void bk_delay_us(UINT32 us);

extern bk_err_t gpio_dev_unmap(gpio_id_t gpio_id);

const uint8_t TPH_ADDR_TABLE[25] = {
    0x07, 0x0B, 0x13, 0x0D, 0x15, 0x19, 0x0E, 0x16, 0x26, 0x1A, 
    0x2A, 0x32, 0x1C, 0x2C, 0x4C, 0x34, 0x54, 0x64, 0x38, 0x58, 
    0x68, 0x70, 0x23, 0x43, 0x25
};

static const gpio_id_t s_pins[4] = { PIN_TPH_S1, PIN_TPH_S2, PIN_TPH_S3, PIN_TPH_S4 };
static const gpio_id_t d_pins[6] = { PIN_TPH_D1, PIN_TPH_D2, PIN_TPH_D3, PIN_TPH_D4, PIN_TPH_D5, PIN_TPH_D6 };
static const gpio_id_t a_pins[7] = { PIN_TPH_A1, PIN_TPH_A2, PIN_TPH_A3, PIN_TPH_A4, PIN_TPH_A5, PIN_TPH_A6, PIN_TPH_A7 };



// ==========================================
// DWT 硬件绝对精准微秒延时
// ==========================================
#define DWT_CR         (*(volatile uint32_t *)0xE0001000)
#define DWT_CYCCNT     (*(volatile uint32_t *)0xE0001004)
#define DEMCR          (*(volatile uint32_t *)0xE000EDFC)
#define PRINT_LOGI(...) printf("[PRINTER_APP] " __VA_ARGS__)
#define PRINT_LOGE(...) printf("[PRINTER_ERR] " __VA_ARGS__)

void dwt_delay_init(void) {
    DEMCR |= (1 << 24);    
    DWT_CYCCNT = 0;        
    DWT_CR |= (1 << 0);    
}

static inline void print_delay_us(uint32_t us) {
    uint32_t start_cycles = DWT_CYCCNT;
    uint32_t wait_cycles = us * 480; // 480MHz
    while ((DWT_CYCCNT - start_cycles) < wait_cycles);
}

static void safe_tph_gpio_out(gpio_id_t pin) {
    gpio_dev_unmap(pin); 
    gpio_config_t cfg = {
        .io_mode = GPIO_OUTPUT_ENABLE,
        .pull_mode = GPIO_PULL_DISABLE,
        .func_mode = GPIO_SECOND_FUNC_DISABLE
    };
    bk_gpio_set_config(pin, &cfg);
}

bk_err_t tph_gpio_init(void) {
    bk_gpio_driver_init();

    safe_tph_gpio_out(PIN_VL_ENABLE);
    safe_tph_gpio_out(PIN_TPH_ENABLE);
    safe_tph_gpio_out(PIN_SCOPE_TRIGGER);
    safe_tph_gpio_out(PIN_TPH_CE);

    for (int i = 0; i < 4; i++) {
        safe_tph_gpio_out(s_pins[i]);
        GPIO_UP(s_pins[i]);
    }
    for (int i = 0; i < 6; i++) {
        safe_tph_gpio_out(d_pins[i]);
        GPIO_DOWN(d_pins[i]);
    }
    for (int i = 0; i < 7; i++) {
        safe_tph_gpio_out(a_pins[i]);
        GPIO_DOWN(a_pins[i]);
    }

    GPIO_DOWN(PIN_VL_ENABLE);
    GPIO_DOWN(PIN_TPH_ENABLE);
    GPIO_DOWN(PIN_TPH_CE);
    GPIO_DOWN(PIN_SCOPE_TRIGGER);

    return BK_OK;
}

void tph_power_on(void) {
    TPH_LOGI("Enabling Power Rails...\r\n");
    bk_motor_boost_power(1);
    rtos_delay_milliseconds(30); 

    GPIO_UP(PIN_VL_ENABLE);
    rtos_delay_milliseconds(10); 

    GPIO_UP(PIN_TPH_ENABLE);
    rtos_delay_milliseconds(10);
}

void tph_power_off(void) {
    GPIO_DOWN(PIN_TPH_CE);
    GPIO_DOWN(PIN_TPH_ENABLE);
    GPIO_DOWN(PIN_VL_ENABLE);
    rtos_delay_milliseconds(5);
    bk_motor_boost_power(0);
}
/**
 * @brief 【生产级/普适性】M0333N 喷头单列打火驱动函数
 * @note  直接从 col_data 中读取任意图像点阵，零临时内存占用，速度极快
 */
__IRAM_SEC void tph_fire_one_columnbak2(const TphTestColumn_t *col_data) {

	GPIO_UP(PIN_TPH_CE);

    // 25 组典型地址打印循环 ( Add 1 ~ Add 25 )
    for (uint8_t addr = 0; addr < 25; addr++) {
		

        // A. 建立地址 A1-A7
        uint8_t addr_val = TPH_ADDR_TABLE[addr];
        for (int a = 0; a < 7; a++) {
            if ((addr_val >> a) & 0x01) GPIO_UP(a_pins[a]);
            else GPIO_DOWN(a_pins[a]);
        }
      //  print_delay_us(1); // 地址建立时间

        // B. 依次对 S1, S2, S3, S4 装载数据
        for (uint8_t section = 0; section < 4; section++) {
            
            // 计算当前 Section 下各 Domain 的 0~99 垂直喷孔索引
            uint32_t idx = (section * 25) + addr;
            uint32_t even_idx = 2 * idx;
            uint32_t odd_idx  = even_idx + 1;

            // ★ 生产级优化：直接从源结构体中提取位，省去 600 字节的临时数组分配与移位开销 ★
            
            // 1. 青色通道 (c_data) -> D1 (偶), D2 (奇)
            uint8_t c_even = (col_data->c_data[even_idx / 8] >> (even_idx % 8)) & 0x01;
            uint8_t c_odd  = (col_data->c_data[odd_idx / 8] >> (odd_idx % 8)) & 0x01;

            // 2. 品红通道 (m_data) -> D3 (偶), D4 (奇)
            uint8_t m_even = (col_data->m_data[even_idx / 8] >> (even_idx % 8)) & 0x01;
            uint8_t m_odd  = (col_data->m_data[odd_idx / 8] >> (odd_idx % 8)) & 0x01;

            // 3. 黄色通道 (y_data) -> D5 (偶), D6 (奇)
            uint8_t y_even = (col_data->y_data[even_idx / 8] >> (even_idx % 8)) & 0x01;
            uint8_t y_odd  = (col_data->y_data[odd_idx / 8] >> (odd_idx % 8)) & 0x01;

             
            // 4. 精准输出到对应的 D1~D6 数据引脚
            if (c_even) 
            {
               GPIO_UP(PIN_TPH_D1);
               GPIO_DOWN(s_pins[section]);
			   print_delay_us(1); 
			   GPIO_DOWN(PIN_TPH_D1);
			   print_delay_us(1);
		       GPIO_UP(s_pins[section]);
            }
			else
				 GPIO_DOWN(PIN_TPH_D1); // D1: Y 偶数孔
            if (c_odd) 
			{
			   GPIO_UP(PIN_TPH_D2);
               GPIO_DOWN(s_pins[section]);
			   print_delay_us(2); 
			   GPIO_DOWN(PIN_TPH_D2);
			   print_delay_us(1);
		       GPIO_UP(s_pins[section]);
			}
			else
			  GPIO_DOWN(PIN_TPH_D2); // D2: Y 奇数孔
            if (m_even)
			{
			   GPIO_UP(PIN_TPH_D3);
               GPIO_DOWN(s_pins[section]);
			   print_delay_us(1); 
			   GPIO_DOWN(PIN_TPH_D3);
			   print_delay_us(1);
		       GPIO_UP(s_pins[section]);
            }
			else GPIO_DOWN(PIN_TPH_D3); // D3: M 偶数孔
            if (m_odd)
			{
			   GPIO_UP(PIN_TPH_D4);
               GPIO_DOWN(s_pins[section]);
			   print_delay_us(1); 
			   GPIO_DOWN(PIN_TPH_D4);
			   print_delay_us(1);
		       GPIO_UP(s_pins[section]);
			}
			  else GPIO_DOWN(PIN_TPH_D4); // D4: M 奇数孔
            if (y_even)
			{  
			   GPIO_UP(PIN_TPH_D5);
               GPIO_DOWN(s_pins[section]);
			   print_delay_us(1); 
			   GPIO_DOWN(PIN_TPH_D5);
			   print_delay_us(1);
		       GPIO_UP(s_pins[section]);
			} 
			 else GPIO_DOWN(PIN_TPH_D5); // D5: C 偶数孔
            if (y_odd)
			{
			   GPIO_UP(PIN_TPH_D6);
               GPIO_DOWN(s_pins[section]);
			   print_delay_us(1); 
			   GPIO_DOWN(PIN_TPH_D6);
			   print_delay_us(1);
		       GPIO_UP(s_pins[section]);
			}
			else GPIO_DOWN(PIN_TPH_D6); // D6: C 奇数孔
       
        }

      

      
        // 组间回填延时 20us
        print_delay_us(20); 
    }
	  GPIO_DOWN(PIN_TPH_CE);
}


// ==========================================
// 诊断彩条与网格图案生成
// ==========================================
void generate_diagnostic_pattern(uint32_t col_idx, TphTestColumn_t *out_col) {
    for (int i = 0; i < 25; i++) {
        out_col->c_data[i] = 0x00;
        out_col->m_data[i] = 0x00;
        out_col->y_data[i] = 0x00;
    }

    // 划分为 4 个色块区域
    uint32_t zone = col_idx / 50;
    for (int i = 0; i < 25; i++) {
        uint8_t pattern_mask = 0xee; // 带诊断网格的线条

        switch (zone) {
            case 0: out_col->c_data[i] = pattern_mask; break; // 青色 (C)
            case 1: out_col->m_data[i] = pattern_mask; break; // 品红 (M)
            case 2: out_col->y_data[i] = pattern_mask; break; // 黄色 (Y)
            case 3: // 黑色 (K)
                out_col->c_data[i] = pattern_mask;
                out_col->m_data[i] = pattern_mask;
                out_col->y_data[i] = pattern_mask;
                break;
        }
    }
}

static void sweep_and_print_one_line(void) {
    TphTestColumn_t col_data;

    GPIO_UP(TPH_MOT_DIR);
    print_delay_us(20);

    // U4 加速段
    for (int step = 0; step < 200; step++) {
        uint32_t delay = 1000 - ((1000 - 300) * step / 200);
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }

    // 匀速打火段 (200 列)
    for (uint32_t col = 0; col < 200; col++) {
        generate_diagnostic_pattern(col, &col_data);
        tph_fire_one_column(&col_data);

        for (int m = 0; m < 4; m++) {
            GPIO_UP(TPH_MOT_STEP);
            print_delay_us(4);
            GPIO_DOWN(TPH_MOT_STEP);
            print_delay_us(300); 
        }
    }

    // U4 减速段
    for (int step = 0; step < 200; step++) {
        uint32_t delay = 300 + ((1000 - 300) * step / 200);
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }
}

static void paper_advance_one_line(uint32_t microsteps) {
    GPIO_DOWN(PAPER_MOT_DIR);
    print_delay_us(20);

    uint32_t int_mask = rtos_disable_int();
    for (uint32_t i = 0; i < microsteps; i++) {
        GPIO_UP(PAPER_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(PAPER_MOT_STEP);
        print_delay_us(250); 
    }
    rtos_enable_int(int_mask);
}

static void carriage_return_home(void) {
    GPIO_DOWN(TPH_MOT_DIR);
    print_delay_us(20);

    for (uint32_t i = 0; i < 1200; i++) {
        uint32_t delay = 200;
        if (i < 200) delay = 800 - (600 * i / 200);
        else if (i > 1000) delay = 200 + (600 * (i - 1000) / 200);

        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }
}

// ============================================================================
// ★ 调校参数：修改此处的进纸微步数，彻底消除行间漏白 ★
// ============================================================================
#define ROW_FEED_STEPS    150  // 如果依然有漏白，请尝试调小至 130 或 120

void run_full_printer_demo(void) {
    PRINT_LOGI("==================================================\r\n");
    PRINT_LOGI("      STARTING FULL INKJET PRINTING DEMO          \r\n");
    PRINT_LOGI("==================================================\r\n");

    dwt_delay_init(); 
    tph_gpio_init();
    bk_motor_gpio_config_init();

    PRINT_LOGI("[1/5] Powering ON System Rails...\r\n");
    tph_power_on(); 
    rtos_delay_milliseconds(100); 

    PRINT_LOGI("[2/5] Waking Up Motors...\r\n");
    
    // U4 Carriage
    GPIO_UP(TPH_MOT_MS1); GPIO_UP(TPH_MOT_MS2); GPIO_UP(TPH_MOT_MS3);
    GPIO_UP(TPH_MOT_SLEEP);
    print_delay_us(100);
    GPIO_UP(TPH_MOT_RES);
    GPIO_DOWN(TPH_MOT_EN); 

    rtos_delay_milliseconds(50); 

    // U5 Paper
    GPIO_UP(PAPER_MOT_MS1); GPIO_UP(PAPER_MOT_MS2); GPIO_UP(PAPER_MOT_MS3);
    GPIO_UP(PAPER_MOT_SLEEP);
    print_delay_us(100);
    GPIO_UP(PAPER_MOT_RES);
    GPIO_DOWN(PAPER_MOT_EN); 

    rtos_delay_milliseconds(10);

    PRINT_LOGI("[3/5] Ultra-Fast Seamless Printing...\r\n");

    for (int row = 1; row <= 6; row++) {
        // 1. 字车扫掠打火
        sweep_and_print_one_line();

        // 2. 进纸（使用可调校的微步数）
        paper_advance_one_line(ROW_FEED_STEPS);

        // 3. 字车复位归位
        carriage_return_home();
    }

    PRINT_LOGI("[4/5] Ejecting Paper...\r\n");
    paper_advance_one_line(800); 

    PRINT_LOGI("[5/5] Safely Powering OFF System...\r\n");
    GPIO_UP(TPH_MOT_EN);   GPIO_DOWN(TPH_MOT_SLEEP);
    GPIO_UP(PAPER_MOT_EN); GPIO_DOWN(PAPER_MOT_SLEEP);
    tph_power_off();

    PRINT_LOGI("==================================================\r\n");
    PRINT_LOGI("      PRINTING COMPLETED SUCCESSFULLY!            \r\n");
    PRINT_LOGI("==================================================\r\n");
}







/**
 * @brief 精确延时 1 微秒 (基于 480MHz 主频)
 * @note  1us = 480 个时钟周期
 */
__IRAM_SEC void delay_1us(void)
{
    // 使用 volatile 防止编译器优化掉 NOP 指令
    volatile uint32_t i;
    for (i = 0; i < 11; i++) {
      __asm volatile( "nop" );
    }
}
__IRAM_SEC void delay_400ns(void)
{
    // 使用 volatile 防止编译器优化掉 NOP 指令
   __asm volatile("nop; nop; nop; nop; nop; nop; nop; nop; nop; nop;");
	__asm volatile("nop; nop; nop; nop; nop; nop; nop; nop; nop; nop;");
	__asm volatile("nop; nop; nop; nop; nop; nop; nop; nop; nop; nop;");
}


/**
 * @brief 精确延时 2 微秒 (基于 480MHz 主频)
 * @note  2us = 960 个时钟周期
 */
__IRAM_SEC void delay_2us(void)
{
    // 使用 volatile 防止编译器优化掉 NOP 指令
    volatile uint32_t i;
    for (i = 0; i < 22; i++) {
        __asm volatile( "nop" );
    }
}
// --- 3. 查找表 (LUT) ---
// 这些表将在初始化时生成，将逻辑值(0/1)转换为寄存器写入值(0/2)
static uint32_t LUT_A[128][7]; // 7个地址引脚，支持128个地址
static uint32_t LUT_D[64][6];  // 6个数据引脚，支持64个数据值

// --- 4. 初始化函数 ---
// 在系统启动时调用一次，预计算所有可能的组合
void TPH_Init_LUT(void) {
    // 预计算地址引脚的查找表
    for (int addr = 0; addr < 128; addr++) {
        LUT_A[addr][0] = (addr & (1 << 0)) ? 2 : 0; // A1
        LUT_A[addr][1] = (addr & (1 << 1)) ? 2 : 0; // A2
        LUT_A[addr][2] = (addr & (1 << 2)) ? 2 : 0; // A3
        LUT_A[addr][3] = (addr & (1 << 3)) ? 2 : 0; // A4
        LUT_A[addr][4] = (addr & (1 << 4)) ? 2 : 0; // A5
        LUT_A[addr][5] = (addr & (1 << 5)) ? 2 : 0; // A6
        LUT_A[addr][6] = (addr & (1 << 6)) ? 2 : 0; // A7
    }

    // 预计算数据引脚的查找表
    for (int data = 0; data < 64; data++) {
        LUT_D[data][0] = (data & (1 << 0)) ? 2 : 0; // D1
        LUT_D[data][1] = (data & (1 << 1)) ? 2 : 0; // D2
        LUT_D[data][2] = (data & (1 << 2)) ? 2 : 0; // D3
        LUT_D[data][3] = (data & (1 << 3)) ? 2 : 0; // D4
        LUT_D[data][4] = (data & (1 << 4)) ? 2 : 0; // D5
        LUT_D[data][5] = (data & (1 << 5)) ? 2 : 0; // D6
    }
}



// ==========================================
// 完美解决 A1 脉冲宽度，使其与 CE 完全对齐的代码
// ==========================================
__IRAM_SEC void tph_fire_one_column_relbak(const TphTestColumn_t *col_data) {
    uint8_t bit_600[600];

    for (int i = 0; i < 200; i++) {
        bit_600[i]       = (col_data->c_data[i / 8] >> (i % 8)) & 0x01; // C
        bit_600[200 + i] = (col_data->m_data[i / 8] >> (i % 8)) & 0x01; // M
        bit_600[400 + i] = (col_data->y_data[i / 8] >> (i % 8)) & 0x01; // Y
    }
	GPIO_UP(PIN_TPH_CE);
//	int j=0;
//while(j++<10000)
{
    // 25 组典型地址打印循环 ( Add 1 ~ Add 25 )
    for (uint8_t addr = 0; addr < 25; addr++) {

        // A. 建立地址 A1-A7
        uint8_t addr_val = TPH_ADDR_TABLE[addr];
        for (int a = 0; a < 7; a++) {
            if ((addr_val >> a) & 0x01) GPIO_UP(a_pins[a]);
            else GPIO_DOWN(a_pins[a]);
        }
       
       
	    //bk_delay_us(1);
        // B. 依次对 S1, S2, S3, S4 装载 D1-D6 数据并锁存
        for (uint8_t section = 0; section < 4; section++) {
		
            uint8_t d_data = 0;
            for (uint8_t d = 0; d < 6; d++) {
                uint32_t nozzle_idx = (addr * 24) + (section * 6) + d;
                if (bit_600[nozzle_idx]) d_data |= (1 << d);
           
            // 输出 D1-D6 数据         
                if ((d_data >> d) & 0x01) GPIO_UP(d_pins[d]);
                else GPIO_DOWN(d_pins[d]);
            
			//delay_400ns();
            // S[section] 锁存负脉冲 (高 -> 低 -> 高)
            GPIO_DOWN(s_pins[section]);
           
            // delay_400ns();
           
  		    bk_delay_us(1); 
			GPIO_DOWN(d_pins[d]);
		  //  delay_400ns(); 
		   bk_delay_us(1);
		   GPIO_UP(s_pins[section]);
             
        }
        // C. CE 产生 2us 精确打火脉冲
     }
		//delay_2us();
		//bk_delay_us(2);
      ///  bk_gpio_set_output_low(PIN_TPH_CE);

        //  ：立即将地址 A1-A7 和数据 D1-D6 全部归零拉低！★
        // 这样 A1 的高电平脉宽瞬间缩短为 10us，与样机 CE 脉冲形态彻底重合！
         /*  for (int a = 0; a < 7; a++) {
            GPIO_DOWN(a_pins[a]);
        }
     for (int d = 0; d < 6; d++) {
            GPIO_DOWN(d_pins[d]);
        }*/
        // D. 组间延时 600us（在 600us 期间 A1 为 0V，形成窄脉冲）
       
    }
}
    // 2. 追加停止清零时序 (Stop Sequence)
   // GPIO_UP(PIN_TPH_CE);
   
    GPIO_DOWN(PIN_TPH_CE);
	
	BK_LOGD(NULL, "end current max cpu freq: %d;\r\n",bk_pm_current_max_cpu_freq_get());

    // 3. 墨水回填等待 (列间停顿 1ms)
    rtos_delay_milliseconds(1);
}

// ==========================================
// 辅助：生成单点测试图案（让 D1 像样机一样只有稀疏脉冲）
// ==========================================
void generate_single_dot_pattern(TphTestColumn_t *out_col) {
    for (int i = 0; i < 25; i++) {
        out_col->c_data[i] = 0x00;
        out_col->m_data[i] = 0x00;
        out_col->y_data[i] = 0x00;
    }
    // 仅点亮第一个地址的第一个喷孔
    out_col->c_data[0] = 0x01; 
}


void generate_color_bar_pattern(uint32_t col_idx, TphTestColumn_t *out_col) {
    for (int i = 0; i < 25; i++) {
        out_col->c_data[i] = 0x00;
        out_col->m_data[i] = 0x00;
        out_col->y_data[i] = 0x00;
    }

    uint32_t band = (col_idx / 40) % 4; 
    switch (band) {
        case 0: for (int i = 0; i < 25; i++) out_col->c_data[i] = 0xFF; break;
        case 1: for (int i = 0; i < 25; i++) out_col->m_data[i] = 0xFF; break;
        case 2: for (int i = 0; i < 25; i++) out_col->y_data[i] = 0xFF; break;
        case 3: for (int i = 0; i < 25; i++) {
            out_col->c_data[i] = 0xFF;
            out_col->m_data[i] = 0xFF;
            out_col->y_data[i] = 0xFF;
        } break;
    }
}

void tph_test_static(void) {
    TPH_LOGI("===========================================\r\n");
    TPH_LOGI("Starting TPH Print Test...\r\n");
    TPH_LOGI("===========================================\r\n");
	

    tph_gpio_init();
    bk_motor_gpio_config_init();
    tph_power_on();

    // 唤醒电机驱动
    bk_motor_set_state(1, 1);
    bk_motor_set_state(0, 1);

    bk_motor_set_microstep(1, MODE_1_16_STEP); 
    bk_motor_set_microstep(0, MODE_1_8_STEP);  

    TphTestColumn_t test_col;

    // 示波器触发标志
    bk_gpio_set_output_high(PIN_SCOPE_TRIGGER);
    bk_delay_us(10);
    bk_gpio_set_output_low(PIN_SCOPE_TRIGGER);
	
	TPH_LOGI(" Test 000...\r\n");

    // 扫掠打印 200 列
    for (uint32_t col = 0; col < 2000; col++) {
        generate_color_bar_pattern(col, &test_col);
		
        tph_fire_one_column(&test_col);

        // 字车每次移动 3 微步
        bk_motor_move_run(1, 3, 1, 600); 
    }

    // 复位与出纸
    bk_motor_move_run(1, 600, 0, 400); 
    rtos_delay_milliseconds(50);
    bk_motor_move_run(0, 800, 1, 1000); 

    bk_motor_set_state(1, 0);
    bk_motor_set_state(0, 0);
    tph_power_off();
    TPH_LOGI("Print Test Completed Successfully.\r\n");
}


//50*50 mm 测试


#define TEST_LOGI(...) printf("[50x50_TEST] " __VA_ARGS__)



// ============================================================================
// 1. 配合 6 行无缝拼接的 50x50mm 图案生成器 (1180 x 1200 像素坐标系)
// ============================================================================
void generate_50x50_pattern_calibrated(uint32_t row_idx, uint32_t col_idx, TphTestColumn_t *out_col) {
    for (int i = 0; i < 25; i++) {
        out_col->c_data[i] = 0x00;
        out_col->m_data[i] = 0x00;
        out_col->y_data[i] = 0x00;
    }

    uint32_t x = col_idx; // 全局 X 坐标 (0 ~ 1179)

    for (uint32_t nozzle = 0; nozzle < 200; nozzle++) {
        uint32_t y = row_idx * 200 + nozzle; // 全局 Y 坐标 (0 ~ 1199，完美对应 50mm 高度)

        // A. 50mm 正方形外边框 (四周细线)
        bool is_border = (x < 6 || x > 1170 || y < 6 || y > 1190);
        
        // B. 网格线 (每 200 像素画一条网格)
        bool is_grid   = ((x % 200 == 0) || (y % 200 == 0));

        // C. 1:1 标准大 X 交叉对角斜线
        bool is_cross  = (abs((int)x - (int)y) < 4) || (abs((int)(1180 - x) - (int)y) < 4);

        bool is_line = is_border || is_grid || is_cross;

        // D. 50% 棋盘格降密网格掩码 (防止喷墨量过大)
        uint8_t dither_mask = ((nozzle + col_idx) % 2 == 0) ? 0x55 : 0xAA;

        uint32_t zone = x / 295; // 4 色块区
        uint32_t byte_idx = nozzle / 8;
        uint8_t  bit_mask = (1 << (nozzle % 8));

        if (is_line) {
            // 线条部分打印黑色 (C + M)
            out_col->c_data[byte_idx] |= bit_mask;
            out_col->m_data[byte_idx] |= bit_mask;
        } else {
            // 色块区域降密喷墨
            if (bit_mask & dither_mask) {
                switch (zone) {
                    case 0: out_col->c_data[byte_idx] |= bit_mask; break; // 青色 (C)
                    case 1: out_col->m_data[byte_idx] |= bit_mask; break; // 品红 (M)
                    case 2: out_col->y_data[byte_idx] |= bit_mask; break; // 黄色 (Y)
                    case 3: // 黑色区 (C + M)
                        out_col->c_data[byte_idx] |= bit_mask;
                        out_col->m_data[byte_idx] |= bit_mask;
                        break;
                }
            }
        }
    }
}

// ============================================================================
// 2. 扫掠与归位子函数
// ============================================================================
static void sweep_50mm_line_calibrated(uint32_t row_idx) {
    TphTestColumn_t col_data;

    GPIO_UP(TPH_MOT_DIR);
    print_delay_us(20);

    // 加速段
    for (int step = 0; step < 200; step++) {
        uint32_t delay = 1000 - ((1000 - 300) * step / 200);
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }

    // 匀速打火段：扫掠 1180 列
    for (uint32_t col = 0; col < 1180; col++) {
        generate_50x50_pattern_calibrated(row_idx, col, &col_data);
        tph_fire_one_column(&col_data);

        // 每列移动 6 微步 (宽度覆盖 45mm~50mm)
        for (int m = 0; m < 6; m++) {
            GPIO_UP(TPH_MOT_STEP);
            print_delay_us(4);
            GPIO_DOWN(TPH_MOT_STEP);
            print_delay_us(300); 
        }
    }

    // 减速段
    for (int step = 0; step < 200; step++) {
        uint32_t delay = 300 + ((1000 - 300) * step / 200);
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }
}

static void carriage_return_50mm_home_calibrated(void) {
    GPIO_DOWN(TPH_MOT_DIR);
    print_delay_us(20);

    uint32_t total_return_steps = 7480;
    for (uint32_t i = 0; i < total_return_steps; i++) {
        uint32_t delay = 200; 
        if (i < 400) delay = 800 - (600 * i / 400);
        else if (i > 7080) delay = 200 + (600 * (i - 7080) / 400);

        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }
}

// ============================================================================
// 3. 【精准 50mm x 50mm 打印入口】
// ============================================================================
void print_50x50mm_test_pattern(void) {
    TEST_LOGI("==================================================\r\n");
    TEST_LOGI("   STARTING ACCURATE 50mm x 50mm PRINT TEST       \r\n");
    TEST_LOGI("==================================================\r\n");

    dwt_delay_init(); 
    tph_gpio_init();
    bk_motor_gpio_config_init();

    tph_power_on(); 
    rtos_delay_milliseconds(100); 

    // 马达使能 (1/16 细分)
    GPIO_UP(TPH_MOT_MS1); GPIO_UP(TPH_MOT_MS2); GPIO_UP(TPH_MOT_MS3);
    GPIO_UP(TPH_MOT_SLEEP);
    print_delay_us(100);
    GPIO_UP(TPH_MOT_RES);
    GPIO_DOWN(TPH_MOT_EN); 

    rtos_delay_milliseconds(50); 

    GPIO_UP(PAPER_MOT_MS1); GPIO_UP(PAPER_MOT_MS2); GPIO_UP(PAPER_MOT_MS3);
    GPIO_UP(PAPER_MOT_SLEEP);
    print_delay_us(100);
    GPIO_UP(PAPER_MOT_RES);
    GPIO_DOWN(PAPER_MOT_EN); 

    rtos_delay_milliseconds(10);

    // ★ 关键修改：无缝拼接！只需 6 行，每行走纸 2820 微步 (精准 8.46mm) ★
    for (uint32_t row = 0; row < 6; row++) {
        TEST_LOGI("Printing Row %d/6 (50mm Sweep)...\r\n", row + 1);

        sweep_50mm_line_calibrated(row);

        // ★ 核心改变：走纸 2820 微步 (8.46mm)，消除重叠，精准拉长高度到 50.8mm ★
        paper_advance_one_line(3150); 

        carriage_return_50mm_home_calibrated();
    }

    // 打印完成出纸 50mm
    paper_advance_one_line(5000); 

    // 下电
    GPIO_UP(TPH_MOT_EN);   GPIO_DOWN(TPH_MOT_SLEEP);
    GPIO_UP(PAPER_MOT_EN); GPIO_DOWN(PAPER_MOT_SLEEP);
    tph_power_off();

    TEST_LOGI("==================================================\r\n");
    TEST_LOGI("     50x50mm PRINT COMPLETED PERFECTLY!           \r\n");
    TEST_LOGI("==================================================\r\n");
}



#define PHOTO_ARRAY_LOGI(...) printf("[ICON_PRINT] " __VA_ARGS__)

#define SRC_IMG_WIDTH   128
#define SRC_IMG_HEIGHT  128

// 动态三通道图像内存 (128x128 / 8 = 2048 字节)
static uint8_t g_icon_cyan[2048];
static uint8_t g_icon_magenta[2048];
static uint8_t g_icon_yellow[2048];

// ============================================================================
// 1. 构建真实可识别的具象图案 (彩色大爱心 + 边框) 
// 注：已用纯乘法替换 pow()，100% 规避 Armino SDK 编译错误
// ============================================================================
void build_real_icon_image(void) {
    for (int i = 0; i < 2048; i++) {
        g_icon_cyan[i] = 0x00;
        g_icon_magenta[i] = 0x00;
        g_icon_yellow[i] = 0x00;
    }

    for (int y = 0; y < 128; y++) {
        for (int x = 0; x < 128; x++) {
            uint32_t idx = y * 128 + x;
            uint32_t byte_idx = idx / 8;
            uint8_t  bit_mask = (1 << (idx % 8));

            // A. 外边框 (黑色 = C + M + Y)
            bool is_border = (x < 4 || x > 123 || y < 4 || y > 123);

            // B. 爱心隐式曲线方程 (用纯乘法替代 pow，零数学库依赖)
            double nx = (x - 64.0) / 38.0;
            double ny = (60.0 - y) / 38.0 + 0.3; // 居中与坐标系翻转

            double val_a  = nx * nx + ny * ny - 1.0;
            double val_a3 = val_a * val_a * val_a;     // 替代 pow(val_a, 3)
            double val_b3 = nx * nx * (ny * ny * ny);  // 替代 nx^2 * pow(ny, 3)
            
            bool is_heart = ((val_a3 - val_b3) <= 0.0);

            // Paired controls in the background, outside the heart silhouette.
            int edge = x < 64 ? x : 127 - x;
            // White square above the D3 control identifies it even if mirrored.
            if (x >= 6 && x < 11 && y >= 10 && y < 15) {
                continue;
            }
            if (!is_heart && y >= 18 && y < 114 && edge >= 6 && edge < 17) {
                if (edge < 11) {
                    g_icon_magenta[byte_idx] |= bit_mask;
                } else if (edge >= 12) {
                    g_icon_yellow[byte_idx] |= bit_mask;
                }
                continue;
            }

            if (is_border) {
                // 外框打印黑色
                g_icon_cyan[byte_idx] |= bit_mask;
                g_icon_magenta[byte_idx] |= bit_mask;
                g_icon_yellow[byte_idx] |= bit_mask;
            } 
            else if (is_heart) {
                // 爱心内部打印鲜艳的大红色/品红 (M + Y)
                g_icon_magenta[byte_idx] |= bit_mask;
                g_icon_yellow[byte_idx]  |= bit_mask;
            } 
            else {
                // 背景打印浅青色 (C)
                if ((x + y) % 2 == 0) {
                    g_icon_cyan[byte_idx] |= bit_mask;
                }
            }
        }
    }
}


// ============================================================================
// 2. 图像读取与 21 像素物理错位对齐
// ============================================================================
static inline uint8_t get_icon_pixel(const uint8_t *img_buf, int x, int y) {
    if (x < 0 || x >= SRC_IMG_WIDTH || y < 0 || y >= SRC_IMG_HEIGHT) return 0;
    uint32_t idx = y * SRC_IMG_WIDTH + x;
    return (img_buf[idx / 8] & (1 << (idx % 8))) ? 1 : 0;
}
void generate_icon_from_memory(uint32_t row_idx, uint32_t col_idx, TphTestColumn_t *out_col) {
    for (int i = 0; i < 25; i++) {
        out_col->c_data[i] = 0x00;
        out_col->m_data[i] = 0x00;
        out_col->y_data[i] = 0x00;
    }

    uint32_t curr_x = col_idx; 

    for (uint32_t nozzle = 0; nozzle < 200; nozzle++) {
        uint32_t global_y = row_idx * 200 + nozzle; 
        int src_y = (int)(global_y * SRC_IMG_HEIGHT / 1200);

        uint32_t byte_idx = nozzle / 8;
        uint8_t  bit_mask = (1 << (nozzle % 8));

        // 1. 青色 C (最右侧，X 物理偏移 = 0)
        int src_x_c = (int)(curr_x * SRC_IMG_WIDTH / 1180);
        if (get_icon_pixel(g_icon_cyan, src_x_c, src_y)) {
            out_col->c_data[byte_idx] |= bit_mask;
        }

        // 2. 品红 M (物理落后 889um，精准校准为偏移 12 列)
        if (curr_x >= 12) {
            int src_x_m = (int)((curr_x - 12) * SRC_IMG_WIDTH / 1180);
            if (get_icon_pixel(g_icon_magenta, src_x_m, src_y)) {
                out_col->m_data[byte_idx] |= bit_mask;
            }
        }

        // 3. 黄色 Y (物理落后 1778um，精准校准为偏移 24 列)
        if (curr_x >= 24) {
            int src_x_y = (int)((curr_x - 24) * SRC_IMG_WIDTH / 1180);
            if (get_icon_pixel(g_icon_yellow, src_x_y, src_y)) {
                out_col->y_data[byte_idx] |= bit_mask;
            }
        }
    }
}

void old_generate_icon_from_memoryx(uint32_t row_idx, uint32_t col_idx, TphTestColumn_t *out_col) {
    for (int i = 0; i < 25; i++) {
        out_col->c_data[i] = 0x00;
        out_col->m_data[i] = 0x00;
        out_col->y_data[i] = 0x00;
    }

    uint32_t curr_x = col_idx; 

    for (uint32_t nozzle = 0; nozzle < 200; nozzle++) {
        uint32_t global_y = row_idx * 200 + nozzle; 

        // 缩放映射 (1180x1200 -> 128x128)
        int src_y = (int)(global_y * SRC_IMG_HEIGHT / 1200);

        uint32_t byte_idx = nozzle / 8;
        uint8_t  bit_mask = (1 << (nozzle % 8));

        // 1. 青色 C (最右侧，X 偏移 = 0)
        int src_x_c = (int)(curr_x * SRC_IMG_WIDTH / 1180);
        if (get_icon_pixel(g_icon_cyan, src_x_c, src_y)) {
            out_col->c_data[byte_idx] |= bit_mask;
        }

        // 2. 品红 M (落后 21 像素，X 偏移 = -21)
        if (curr_x >= 21) {
            int src_x_m = (int)((curr_x - 21) * SRC_IMG_WIDTH / 1180);
            if (get_icon_pixel(g_icon_magenta, src_x_m, src_y)) {
                out_col->m_data[byte_idx] |= bit_mask;
            }
        }

        // 3. 黄色 Y (落后 42 像素，X 偏移 = -42)
        if (curr_x >= 42) {
            int src_x_y = (int)((curr_x - 42) * SRC_IMG_WIDTH / 1180);
            if (get_icon_pixel(g_icon_yellow, src_x_y, src_y)) {
                out_col->y_data[byte_idx] |= bit_mask;
            }
        }
    }
}

// ============================================================================
// 3. 扫掠与归位
// ============================================================================
enum {
    ICON_SCAN_STEP_LOW_US = 300,
    CYAN_RATE_SLOW_STEP_LOW_US = 650,
};

typedef enum {
    TPH_ADDRESS_REF,
    TPH_ADDRESS_SETUP,
    TPH_ADDRESS_CE_AFTER_SETUP,
} TphAddressTiming;

enum { TPH_TEST_ADDRESS_SETUP_US = 2 };

static __IRAM_SEC void tph_fire_column_with_address_timing(const TphTestColumn_t *col_data,
                                                         TphAddressTiming timing);

static void sweep_50mm_icon_line(
    uint32_t row_idx, unsigned columns, unsigned step_low_us, TphAddressTiming timing,
    void (*render)(uint32_t, uint32_t, TphTestColumn_t *))
{
    TphTestColumn_t col_data;

    GPIO_UP(TPH_MOT_DIR);
    print_delay_us(20);

    for (int step = 0; step < 200; step++) {
        uint32_t delay = 1000 - ((1000 - step_low_us) * step / 200);
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }

    for (uint32_t col = 0; col < columns; col++) {
        render(row_idx, col, &col_data);
        tph_fire_column_with_address_timing(&col_data, timing);

        for (int m = 0; m < 6; m++) {
            GPIO_UP(TPH_MOT_STEP);
            print_delay_us(4);
            GPIO_DOWN(TPH_MOT_STEP);
            print_delay_us(step_low_us);
        }
    }

    for (int step = 0; step < 200; step++) {
        uint32_t delay = step_low_us + ((1000 - step_low_us) * step / 200);
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }
}

static void carriage_return_50mm_home_icon(unsigned columns) {
    GPIO_DOWN(TPH_MOT_DIR);
    print_delay_us(20);

    const uint32_t total_return_steps = 400 + 6 * columns;
    const uint32_t decel_start = total_return_steps - 400;
    for (uint32_t i = 0; i < total_return_steps; i++) {
        uint32_t delay = 200; 
        if (i < 400) delay = 800 - (600 * i / 400);
        else if (i > decel_start) delay = 200 + (600 * (i - decel_start) / 400);

        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }
}

// ============================================================================
// 4. 【彩色爱心图案打印总入口】print_real_icon_demo
// ============================================================================
enum {
    HEART_FEED_FAULT_CONFIRM_US = 500,
    FEED_SAMPLE_US = 50,
    FEED_LOW_LIMIT = HEART_FEED_FAULT_CONFIRM_US / FEED_SAMPLE_US,
    FEED_SAMPLE_LIMIT = 2000 / FEED_SAMPLE_US
};

static bool heart_feed_paper(unsigned pass, unsigned steps)
{
    unsigned fault_pulses = 0;
    unsigned sent = 0;

    GPIO_DOWN(PAPER_MOT_STEP);
    GPIO_DOWN(PAPER_MOT_DIR);
    GPIO_DOWN(PAPER_MOT_EN);
    rtos_delay_milliseconds(10);
    PHOTO_ARRAY_LOGI("HEART_FEED_BEGIN pass=%u steps=%u ms3_gpio=%u nFAULT45=%d\r\n",
                     pass, steps, (unsigned)PAPER_MOT_MS3, bk_gpio_get_input(PAPER_MOT_nFA));
    print_delay_us(20);

    for (; ; ++sent) {
        if (bk_gpio_get_input(PAPER_MOT_nFA) == 0) {
            // Hold STEP low throughout qualification. Two isolated lows
            // separated by a high do not prove a sustained driver fault.
            ++fault_pulses;
            unsigned low = 1, high = 0;
            for (unsigned sample = 1; ; ++sample) {
                print_delay_us(FEED_SAMPLE_US);
                const int level = bk_gpio_get_input(PAPER_MOT_nFA);
                low = level ? 0 : low + 1;
                high = level ? high + 1 : 0;
                if (sample >= FEED_LOW_LIMIT && high >= 3) {
                    break;
                }
                if (low > FEED_LOW_LIMIT || sample >= FEED_SAMPLE_LIMIT) {
                    GPIO_UP(PAPER_MOT_EN);
                    PHOTO_ARRAY_LOGI("HEART_FEED_STOP pass=%u sent=%u requested=%u reason=%s nFAULT45=%d fault_pulses=%u samples=%u low_run=%u\r\n",
                                     pass, sent, steps, low > FEED_LOW_LIMIT ? "nfault_held_low" : "nfault_unstable",
                                     level, fault_pulses, sample + 1, low);
                    return false;
                }
            }
        }
        if (sent == steps) {
            break;
        }

        // Match the working standalone U5 half-step pulse profile.
        GPIO_UP(PAPER_MOT_STEP);
        print_delay_us(10);
        GPIO_DOWN(PAPER_MOT_STEP);
        print_delay_us(3000);
        if ((sent + 1) % 32 == 0) {
            rtos_delay_milliseconds(1);
        }
    }
    GPIO_UP(PAPER_MOT_EN);
    PHOTO_ARRAY_LOGI("HEART_FEED_DONE pass=%u sent=%u nFAULT45=%d fault_pulses=%u\r\n",
                     pass, sent, bk_gpio_get_input(PAPER_MOT_nFA), fault_pulses);
    return true;
}

static void start_icon_print_motion(void)
{
    tph_power_on();
    rtos_delay_milliseconds(100);

    GPIO_UP(TPH_MOT_MS1); GPIO_UP(TPH_MOT_MS2); GPIO_UP(TPH_MOT_MS3);
    GPIO_UP(TPH_MOT_SLEEP);
    print_delay_us(100);
    GPIO_UP(TPH_MOT_RES);
    GPIO_DOWN(TPH_MOT_EN);

    rtos_delay_milliseconds(50);

    bk_motor_set_microstep(0, MODE_HALF_STEP);
    // Keep the translator awake across scans, with only the H-bridge disabled.
    GPIO_UP(PAPER_MOT_EN);
    GPIO_UP(PAPER_MOT_SLEEP);
    rtos_delay_milliseconds(5);
    GPIO_UP(PAPER_MOT_RES);
    rtos_delay_milliseconds(10);
}

static void disable_icon_heater_for_feed(void)
{
    // Put the head signals in their power-down state. U5 shares the boost
    // supply, so leave the boost and the head logic supply enabled.
    GPIO_DOWN(PIN_TPH_CE);
    for (unsigned bit = 0; bit < 7; ++bit) {
        GPIO_DOWN(a_pins[bit]);
    }
    for (unsigned section = 0; section < 4; ++section) {
        GPIO_DOWN(s_pins[section]);
    }
    print_delay_us(1);
    GPIO_DOWN(PIN_TPH_ENABLE);
    rtos_delay_milliseconds(10);
}

static void enable_icon_heater_after_feed(void)
{
    GPIO_UP(PIN_TPH_ENABLE);
    rtos_delay_milliseconds(10);
    for (unsigned section = 0; section < 4; ++section) {
        GPIO_UP(s_pins[section]);
    }
}

enum {
    HEART_INTERLACE_SHIFT_ROWS = 49,
    HEART_INTERLACE_PHASES = 4,
    HEART_INTERLACE_BANDS = 6,
    HEART_LEGACY_FEED_STEPS = 3150,
    HEART_FEED_STEP_RATIO = 8,
    HEART_IMAGE_COLUMNS = 1180,
    HEART_X_PITCH_CENTI_UM = 4233,
    HEART_SCAN_COLUMNS = HEART_IMAGE_COLUMNS + 43,
};

static unsigned heart_domain_delay_columns(unsigned domain)
{
    // Use the sign verified by the left calibration panel on this sweep.
    const uint32_t distance = map_domain_x[domain] - map_domain_x[5];
    return (distance + HEART_X_PITCH_CENTI_UM / 2) / HEART_X_PITCH_CENTI_UM;
}

static uint32_t heart_pixel_group_hash(unsigned group, unsigned paper_row)
{
    uint32_t tile = group * UINT32_C(0x9E3779B1) ^ paper_row * UINT32_C(0x85EBCA77);
    tile ^= tile >> 16;
    tile *= UINT32_C(0x7FEB352D);
    return tile ^ (tile >> 15);
}

static unsigned heart_pixel_phase(unsigned x, unsigned paper_row, bool four_phases)
{
    const unsigned overlap_phases = 1 + paper_row / HEART_INTERLACE_SHIFT_ROWS;
    if (overlap_phases == 1) {
        return 0;
    }
    if (four_phases && overlap_phases > 2) {
        const unsigned available = overlap_phases < HEART_INTERLACE_PHASES ?
                                   overlap_phases : HEART_INTERLACE_PHASES;
        // Give each available nozzle one position per adjacent column group.
        const uint32_t tile = heart_pixel_group_hash(x / available, paper_row);
        return (x + tile % available) % available;
    }

    const uint32_t tile = heart_pixel_group_hash(x / 8, paper_row);
    return ((tile >> ((x / 2) % 4)) ^ x) & 1u;
}

enum {
    HEART_MY_PHASES = 2 * HEART_INTERLACE_PHASES,
    HEART_EIGHT_PAIR_ROWS = 44,
    HEART_MY_EXTRA_ROWS = 21,
};

// The address pattern repeats every 25 physical rows. The eight shifts
// cover residues 0,3,7,9,13,15,19,21 with opposite parity within each pair.
static unsigned heart_scan_shift(unsigned phase, bool eight_pass)
{
    if (!eight_pass) {
        return phase * HEART_INTERLACE_SHIFT_ROWS;
    }
    return (phase / 2) * HEART_EIGHT_PAIR_ROWS + (phase % 2) * HEART_MY_EXTRA_ROWS;
}

static unsigned heart_my_phase(unsigned x, unsigned paper_row)
{
    unsigned available = HEART_MY_PHASES;
    while (heart_scan_shift(available - 1, true) > paper_row) {
        --available;
    }
    const unsigned rotation = heart_pixel_group_hash(x / available, paper_row) % available;
    return (x + rotation) % available;
}

static unsigned heart_cyan_phase(unsigned x, unsigned paper_row)
{
    if (paper_row < heart_scan_shift(HEART_MY_PHASES - 1, true)) {
        return heart_my_phase(x, paper_row);
    }

    // Adjacent sweeps in each pair differ by 21 rows, so they use opposite
    // data lines. Give each pair three D1 slots and one D2 slot per 16 columns.
    const unsigned pos = (x + heart_pixel_group_hash(x / 16, paper_row)) % 16;
    const unsigned base = 2 * (pos % 4);
    const unsigned cyan_pair = pos < 12 ? 0u : 1u;
    const unsigned first_pair = (paper_row - heart_scan_shift(base, true)) & 1u;
    return base + (cyan_pair ^ first_pair);
}

static bool heart_interlace_pixel(const uint8_t *image, int x, unsigned paper_row,
                                  int src_y, unsigned phase)
{
    if (x < 0 || x >= HEART_IMAGE_COLUMNS) {
        return false;
    }
    unsigned pixel_phase = image == g_icon_cyan
        ? heart_cyan_phase((unsigned)x, paper_row)
        : heart_my_phase((unsigned)x, paper_row);
    // The cyan schedule selects even nozzles 3:1. For magenta, even
    // maps to D3. Flipping the paired sweep favors D4 at equal dot count.
    // Keep the middle quarter and the frame on the original 8-way mask.
    if (image == g_icon_magenta && paper_row >= heart_scan_shift(HEART_MY_PHASES - 1, true) &&
        src_y < 124) {
        const int sx = x * SRC_IMG_WIDTH / HEART_IMAGE_COLUMNS;
        if ((sx >= 4 && sx < 48) || (sx >= 80 && sx < 124)) {
            pixel_phase = heart_cyan_phase((unsigned)x, paper_row) ^ (sx >= 80 ? 1u : 0u);
        }
    }
    if (pixel_phase != phase) {
        return false;
    }
    return get_icon_pixel(image, x * SRC_IMG_WIDTH / HEART_IMAGE_COLUMNS, src_y);
}

static bool my_interlace_ab_pixel(const uint8_t *image, int x, unsigned paper_row,
                                  int src_y, unsigned phase)
{
    enum { FIRST_X = 60, PANEL_PITCH = 280, PANEL_WIDTH = 220 };
    (void)src_y;
    if (x < FIRST_X || paper_row < 160 || paper_row >= 1160) {
        return false;
    }
    const unsigned offset = (unsigned)(x - FIRST_X);
    const unsigned panel = offset / PANEL_PITCH;
    if (panel >= 4 || offset % PANEL_PITCH >= PANEL_WIDTH) {
        return false;
    }
    const uint8_t *panel_image = panel < 2 ? g_icon_magenta : g_icon_yellow;
    return image == panel_image &&
           heart_pixel_phase((unsigned)x, paper_row, panel % 2 != 0) == phase;
}

static bool cyan_repeat_pixel(const uint8_t *image, int x, unsigned paper_row,
                              int src_y, unsigned phase)
{
    enum { FIRST_X = 60, PANEL_PITCH = 280, PANEL_WIDTH = 220 };
    (void)src_y;
    if (image != g_icon_cyan || x < FIRST_X) {
        return false;
    }
    const unsigned offset = (unsigned)(x - FIRST_X);
    if (offset / PANEL_PITCH >= 4 || offset % PANEL_PITCH >= PANEL_WIDTH) {
        return false;
    }

    // Use the same physical nozzles at every paper position.
    const unsigned row = (paper_row - phase * HEART_INTERLACE_SHIFT_ROWS) % 200;
    return (row >= 12 && row < 18) || (row >= 34 && row < 40);
}

enum {
    CYAN_DATA_PATH_AB_PANELS = 4,
    CYAN_DATA_PATH_AB_FEED_ROWS = 224,
    CYAN_DATA_PATH_LINE_WIDTH = 220,
};

typedef bool (*HeartInterlacePixel)(const uint8_t *, int, unsigned, int, unsigned);

static void render_heart_interlace_column(uint32_t scan, uint32_t column, TphTestColumn_t *data,
                                          HeartInterlacePixel pixel)
{
    memset(data, 0, sizeof(*data));
    const bool eight_pass = pixel == heart_interlace_pixel;
    const unsigned phases = eight_pass ? HEART_MY_PHASES : HEART_INTERLACE_PHASES;
    const unsigned phase = scan % phases;
    const unsigned band = scan / phases;
    const unsigned shift = heart_scan_shift(phase, eight_pass);

    // The shifted scan also covers the leading rows of the next band.
    const unsigned first_paper_row = band * 200 + shift;
    for (unsigned physical_row = 0;
         physical_row < 200 && first_paper_row + physical_row < 1200; ++physical_row) {
        const unsigned paper_row = first_paper_row + physical_row;
        const unsigned src_y = paper_row * SRC_IMG_HEIGHT / 1200;
        const unsigned slot = map_row_slot[physical_row];
        const unsigned pair = map_row_pair_bit[physical_row];
        const unsigned bit = 2 * ((slot % 4) * 25 + slot / 4) + pair;
        const unsigned byte = bit / 8;
        const uint8_t mask = 1u << (bit % 8);

        if (pixel(g_icon_cyan, (int)column - (int)heart_domain_delay_columns(pair), paper_row, src_y, phase)) {
            data->c_data[byte] |= mask;
        }
        if (pixel(g_icon_magenta, (int)column - (int)heart_domain_delay_columns(2 + pair), paper_row, src_y, phase)) {
            data->m_data[byte] |= mask;
        }
        if (pixel(g_icon_yellow, (int)column - (int)heart_domain_delay_columns(4 + pair), paper_row, src_y, phase)) {
            data->y_data[byte] |= mask;
        }
    }
}

static void render_interlaced_heart_column(uint32_t scan, uint32_t column, TphTestColumn_t *data)
{
    render_heart_interlace_column(scan, column, data, heart_interlace_pixel);
}

static void render_my_interlace_ab_column(uint32_t scan, uint32_t column, TphTestColumn_t *data)
{
    render_heart_interlace_column(scan, column, data, my_interlace_ab_pixel);
}

static void render_cyan_repeat_column(uint32_t scan, uint32_t column, TphTestColumn_t *data)
{
    render_heart_interlace_column(scan, column, data, cyan_repeat_pixel);
}

static void render_cyan_data_path_ab_column(uint32_t scan, uint32_t column, TphTestColumn_t *data)
{
    enum { FIRST_X = 60, SECTION_PITCH = 280 };
    const unsigned band = scan / HEART_INTERLACE_PHASES;
    const unsigned pair = band == 1 || band == 2 ? 1 : 0;
    const unsigned delay = heart_domain_delay_columns(pair);
    memset(data, 0, sizeof(*data));
    if (column < FIRST_X + delay) {
        return;
    }

    const unsigned offset = column - FIRST_X - delay;
    const unsigned section = offset / SECTION_PITCH;
    if (section >= 4 || offset % SECTION_PITCH >= CYAN_DATA_PATH_LINE_WIDTH) {
        return;
    }

    // Both data lines print into the same four X windows. Each bit is one physical nozzle.
    for (unsigned addr = 0; addr < 25; ++addr) {
        const unsigned bit = 2 * (section * 25 + addr) + pair;
        data->c_data[bit / 8] |= (uint8_t)(1u << (bit % 8));
    }
}

static unsigned heart_feed_position(unsigned paper_row)
{
    const unsigned denominator = 200 * HEART_FEED_STEP_RATIO;
    return (paper_row * HEART_LEGACY_FEED_STEPS + denominator / 2) / denominator;
}

typedef enum {
    ICON_JOB_HEART,
    ICON_JOB_MY_INTERLACE_AB,
    ICON_JOB_CYAN_RATE_AB,
    ICON_JOB_CYAN_DATA_PATH_AB,
} IconPrintJob;

static void print_heart_interlace_job(IconPrintJob job)
{
    static const char *const titles[] = {
        [ICON_JOB_HEART] = "STARTING PRINTING REAL COLOR HEART ICON",
        [ICON_JOB_MY_INTERLACE_AB] = "STARTING M/Y INTERLACE A/B",
        [ICON_JOB_CYAN_RATE_AB] = "STARTING CYAN FIRING RATE A/B",
        [ICON_JOB_CYAN_DATA_PATH_AB] = "STARTING CYAN DATA-PATH COMPARISON",
    };
    static const char *const end_markers[] = {
        [ICON_JOB_HEART] = "HEART_PRINT_END",
        [ICON_JOB_MY_INTERLACE_AB] = "MY_INTERLACE_AB_END",
        [ICON_JOB_CYAN_RATE_AB] = "CYAN_RATE_AB_END",
        [ICON_JOB_CYAN_DATA_PATH_AB] = "CYAN_DATA_PATH_AB_END",
    };
    static void (*const renderers[])(uint32_t, uint32_t, TphTestColumn_t *) = {
        [ICON_JOB_HEART] = render_interlaced_heart_column,
        [ICON_JOB_MY_INTERLACE_AB] = render_my_interlace_ab_column,
        [ICON_JOB_CYAN_RATE_AB] = render_cyan_repeat_column,
        [ICON_JOB_CYAN_DATA_PATH_AB] = render_cyan_data_path_ab_column,
    };
    PHOTO_ARRAY_LOGI("==================================================\r\n");
    PHOTO_ARRAY_LOGI("%s\r\n", titles[job]);
    PHOTO_ARRAY_LOGI("==================================================\r\n");

    dwt_delay_init();
    tph_gpio_init();
    bk_motor_gpio_config_init();

    const bool nozzle_map = job == ICON_JOB_CYAN_DATA_PATH_AB;
    if (nozzle_map) {
        PHOTO_ARRAY_LOGI("CYAN_DATA_PATH_AB order=D1,D2,D2,D1 sections=S1,S2,S3,S4 nozzles_per_panel=100 dots_per_nozzle=%u d1_gpio=%u d2_gpio=%u\r\n",
                         (unsigned)CYAN_DATA_PATH_LINE_WIDTH, (unsigned)PIN_TPH_D1, (unsigned)PIN_TPH_D2);
    } else if (job == ICON_JOB_CYAN_RATE_AB) {
        PHOTO_ARRAY_LOGI("CYAN_RATE_AB order=A,B,A,B,A,B nozzle_rows=12..17,34..39 scans_per_band=%u a_step_low_us=%u b_step_low_us=%u x_direction=reverse\r\n",
                         (unsigned)HEART_INTERLACE_PHASES, (unsigned)ICON_SCAN_STEP_LOW_US,
                         (unsigned)CYAN_RATE_SLOW_STEP_LOW_US);
    } else if (job == ICON_JOB_MY_INTERLACE_AB) {
        PHOTO_ARRAY_LOGI("MY_INTERLACE_AB order=M2,M4,Y2,Y4 rows=160..1159 bands=%u scans_per_band=%u shift_rows=%u x_direction=reverse\r\n",
                         (unsigned)HEART_INTERLACE_BANDS, (unsigned)HEART_INTERLACE_PHASES,
                         (unsigned)HEART_INTERLACE_SHIFT_ROWS);
    } else {
        PHOTO_ARRAY_LOGI("HEART_INTERLACE heart=M+Y spread25=44_21 feed_guard=sample50 m_pair=D3_75,REF,D4_75 marker=D3 controls=M,Y,Y,M bands=%u scans_per_band=%u magenta_phases=8 yellow_phases=8 extra_rows=%u cyan_phases=8 cyan_d1_weight=12/16 cyan_weight_start_row=%u cross_band=1 shift_rows=%u fault_confirm_us=%u x_direction=reverse x_domain_cols=%u,%u,%u,%u,%u,%u\r\n",
                         (unsigned)HEART_INTERLACE_BANDS, (unsigned)HEART_MY_PHASES, (unsigned)HEART_MY_EXTRA_ROWS,
                         heart_scan_shift(HEART_MY_PHASES - 1, true),
                         (unsigned)HEART_EIGHT_PAIR_ROWS, (unsigned)HEART_FEED_FAULT_CONFIRM_US,
                         heart_domain_delay_columns(0), heart_domain_delay_columns(1),
                         heart_domain_delay_columns(2), heart_domain_delay_columns(3),
                         heart_domain_delay_columns(4), heart_domain_delay_columns(5));

        // 构建爱心图案
        build_real_icon_image();
    }

    start_icon_print_motion();

    bool feed_ok = true;
    unsigned prior_half_steps = 0;
    const bool eight_pass = job == ICON_JOB_HEART;
    const unsigned phases = eight_pass ? HEART_MY_PHASES : HEART_INTERLACE_PHASES;
    const unsigned scan_stride = nozzle_map ? phases : 1;
    const unsigned bands = nozzle_map ? CYAN_DATA_PATH_AB_PANELS : HEART_INTERLACE_BANDS;
    for (unsigned scan = 0; scan < bands * phases; scan += scan_stride) {
        const unsigned band = scan / phases;
        const unsigned phase = scan % phases;
        const unsigned next_scan = scan + scan_stride;
        const unsigned band_pitch = nozzle_map ? CYAN_DATA_PATH_AB_FEED_ROWS : 200;
        const unsigned next_row = (next_scan / phases) * band_pitch +
                                  heart_scan_shift(next_scan % phases, eight_pass);
        const unsigned next_half_steps = heart_feed_position(next_row);
        if (scan != 0) {
            enable_icon_heater_after_feed();
        }
        const bool slow = job == ICON_JOB_CYAN_RATE_AB && band % 2 != 0;
        const unsigned step_low_us = slow ? CYAN_RATE_SLOW_STEP_LOW_US : ICON_SCAN_STEP_LOW_US;
        if (job == ICON_JOB_CYAN_RATE_AB && phase == 0) {
            PHOTO_ARRAY_LOGI("CYAN_RATE_AB_BAND band=%u profile=%c first_scan=%u step_low_us=%u\r\n",
                             band + 1, slow ? 'B' : 'A', scan + 1, step_low_us);
        }
        PHOTO_ARRAY_LOGI("HEART_INTERLACE_SCAN band=%u subpass=%u\r\n", band + 1, phase + 1);
        sweep_50mm_icon_line(scan, HEART_SCAN_COLUMNS, step_low_us, TPH_ADDRESS_REF, renderers[job]);
        disable_icon_heater_for_feed();
        PHOTO_ARRAY_LOGI("HEART_SWEEP_DONE scan=%u\r\n", scan + 1);

        // Disable only the carriage output bridge, preserving its translator phase.
        GPIO_UP(TPH_MOT_EN);
        feed_ok = heart_feed_paper(scan / scan_stride + 1, next_half_steps - prior_half_steps);
        prior_half_steps = next_half_steps;
        GPIO_DOWN(TPH_MOT_EN);
        rtos_delay_milliseconds(10);
        carriage_return_50mm_home_icon(HEART_SCAN_COLUMNS);
        PHOTO_ARRAY_LOGI("HEART_RETURN_DONE scan=%u feed_ok=%u\r\n", scan + 1, (unsigned)feed_ok);
        if (!feed_ok) {
            break;
        }
    }

    GPIO_UP(TPH_MOT_EN);
    if (feed_ok) {
        feed_ok = heart_feed_paper(0, 625);
    }

    GPIO_DOWN(TPH_MOT_SLEEP);
    GPIO_UP(PAPER_MOT_EN); GPIO_DOWN(PAPER_MOT_SLEEP);
    tph_power_off();

    PHOTO_ARRAY_LOGI("==================================================\r\n");
    PHOTO_ARRAY_LOGI("%s status=%s\r\n", end_markers[job],
                     feed_ok ? "complete" : "paper_feed_fault");
    PHOTO_ARRAY_LOGI("==================================================\r\n");
}

void print_real_icon_demo(void)
{
    print_heart_interlace_job(ICON_JOB_HEART);
}

void print_my_interlace_ab_demo(void)
{
    print_heart_interlace_job(ICON_JOB_MY_INTERLACE_AB);
}

void print_cyan_rate_ab_demo(void)
{
    print_heart_interlace_job(ICON_JOB_CYAN_RATE_AB);
}

void print_cyan_data_path_ab_demo(void)
{
    print_heart_interlace_job(ICON_JOB_CYAN_DATA_PATH_AB);
}


enum {
    RED_BANDING_ROW_SHIFT = 24,
    RED_BANDING_FEED_HALF_STEPS = 47, // 24 * 3150 / (200 * 8), rounded.
    RED_BANDING_LEFT = 100,
    RED_BANDING_RIGHT = 650,
    RED_BANDING_WIDTH = 400,
};

static void render_red_banding_column(uint32_t pass, uint32_t column, TphTestColumn_t *data)
{
    memset(data, 0, sizeof(*data));
    const bool left = column >= RED_BANDING_LEFT &&
                      column < RED_BANDING_LEFT + RED_BANDING_WIDTH;
    const bool right = column >= RED_BANDING_RIGHT &&
                       column < RED_BANDING_RIGHT + RED_BANDING_WIDTH;
    if ((!left && !right) || (pass && !right)) {
        return;
    }

    // Assign each right-hand pixel to one of two scans, using different nozzle
    // rows for the same paper row. The left-hand panel uses only the first scan.
    const unsigned shift = pass ? RED_BANDING_ROW_SHIFT : 0;
    const unsigned column_pair = (column - (left ? RED_BANDING_LEFT : RED_BANDING_RIGHT)) / 2;
    for (unsigned physical_row = RED_BANDING_ROW_SHIFT - shift;
         physical_row < 200 - shift; ++physical_row) {
        const unsigned paper_row = physical_row + shift;
        if (right && ((column_pair + paper_row) & 1u) != pass) {
            continue;
        }
        const unsigned slot = map_row_slot[physical_row];
        const unsigned bit = 2 * ((slot % 4) * 25 + slot / 4) + map_row_pair_bit[physical_row];
        const uint8_t mask = 1u << (bit % 8);
        data->m_data[bit / 8] |= mask;
        data->y_data[bit / 8] |= mask;
    }
}

void print_red_banding_test(void)
{
    PHOTO_ARRAY_LOGI("RED_BANDING order=SINGLE,INTERLACED rows=176 columns=400 shift_rows=%u feed_half_steps=%u\r\n",
                     (unsigned)RED_BANDING_ROW_SHIFT, (unsigned)RED_BANDING_FEED_HALF_STEPS);
    dwt_delay_init();
    tph_gpio_init();
    bk_motor_gpio_config_init();
    start_icon_print_motion();

    sweep_50mm_icon_line(0, 1222, ICON_SCAN_STEP_LOW_US, TPH_ADDRESS_REF, render_red_banding_column);
    disable_icon_heater_for_feed();
    bool feed_ok = heart_feed_paper(1, RED_BANDING_FEED_HALF_STEPS);
    carriage_return_50mm_home_icon(1222);
    if (feed_ok) {
        enable_icon_heater_after_feed();
        sweep_50mm_icon_line(1, 1222, ICON_SCAN_STEP_LOW_US, TPH_ADDRESS_REF, render_red_banding_column);
        disable_icon_heater_for_feed();
        carriage_return_50mm_home_icon(1222);
        feed_ok = heart_feed_paper(0, 625);
    }

    bk_motor_set_state(1, 0);
    bk_motor_set_state(0, 0);
    tph_power_off();
    PHOTO_ARRAY_LOGI("RED_BANDING_END status=%s\r\n", feed_ok ? "complete" : "paper_feed_fault");
}

#define STEP1_LOGI(...) printf("[STEP1_PUR_M] " __VA_ARGS__)

#define SRC_IMG_WIDTH   128
#define SRC_IMG_HEIGHT  128

static uint8_t g_pure_magenta_heart[2048]; // 仅保留品红单通道内存

// ============================================================================
// 1. 构建纯品红爱心 (无背景、无外框、无其它颜色)
// ============================================================================
void build_pure_magenta_heart(void) {
    for (int i = 0; i < 2048; i++) {
        g_pure_magenta_heart[i] = 0x00;
    }

    for (int y = 0; y < 128; y++) {
        for (int x = 0; x < 128; x++) {
            uint32_t idx = y * 128 + x;
            uint32_t byte_idx = idx / 8;
            uint8_t  bit_mask = (1 << (idx % 8));

            // 爱心隐式方程
            double nx = (x - 64.0) / 38.0;
            double ny = (60.0 - y) / 38.0 + 0.3;

            double val_a  = nx * nx + ny * ny - 1.0;
            double val_a3 = val_a * val_a * val_a;
            double val_b3 = nx * nx * (ny * ny * ny);
            
            bool is_heart = ((val_a3 - val_b3) <= 0.0);

            if (is_heart) {
                // ★ 只向品红通道写入 100% 实心点阵 ★
                g_pure_magenta_heart[byte_idx] |= bit_mask;
            }
        }
    }
}

// 提取单色像素
static inline uint8_t get_pure_m_pixel(int x, int y) {
    if (x < 0 || x >= SRC_IMG_WIDTH || y < 0 || y >= SRC_IMG_HEIGHT) return 0;
    uint32_t idx = y * SRC_IMG_WIDTH + x;
    return (g_pure_magenta_heart[idx / 8] & (1 << (idx % 8))) ? 1 : 0;
}

// 生成纯品红单列点阵 (单色无需做 X 轴跨通道偏移)
void generate_pure_m_column(uint32_t row_idx, uint32_t col_idx, TphTestColumn_t *out_col) {
    for (int i = 0; i < 25; i++) {
        out_col->c_data[i] = 0x00;
        out_col->m_data[i] = 0x00;
        out_col->y_data[i] = 0x00;
    }

    for (uint32_t nozzle = 0; nozzle < 200; nozzle++) {
        uint32_t global_y = row_idx * 200 + nozzle; 
        int src_y = (int)(global_y * SRC_IMG_HEIGHT / 1200);
        int src_x = (int)(col_idx * SRC_IMG_WIDTH / 1180);

        uint32_t byte_idx = nozzle / 8;
        uint8_t  bit_mask = (1 << (nozzle % 8));

        // 仅将数据塞品质品红 m_data
        if (get_pure_m_pixel(src_x, src_y)) {
            out_col->m_data[byte_idx] |= bit_mask;
        }
    }
}

// 扫掠单行
static void sweep_pure_m_line(uint32_t row_idx) {
    TphTestColumn_t col_data;

    GPIO_UP(TPH_MOT_DIR);
    print_delay_us(20);

    for (int step = 0; step < 200; step++) {
        uint32_t delay = 1000 - ((1000 - 300) * step / 200);
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }

    for (uint32_t col = 0; col < 1180; col++) {
        generate_pure_m_column(row_idx, col, &col_data);
        tph_fire_one_column(&col_data);

        for (int m = 0; m < 6; m++) {
            GPIO_UP(TPH_MOT_STEP);
            print_delay_us(4);
            GPIO_DOWN(TPH_MOT_STEP);
            print_delay_us(300); 
        }
    }

    for (int step = 0; step < 200; step++) {
        uint32_t delay = 300 + ((1000 - 300) * step / 200);
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }
}

// ============================================================================
// 【步骤一入口】只打印白纸上的纯品红爱心
// ============================================================================
void test_step1_pure_magenta_heart(void) {
    STEP1_LOGI("==================================================\r\n");
    STEP1_LOGI("  STEP 1: PRINTING PURE MAGENTA HEART ON WHITE    \r\n");
    STEP1_LOGI("==================================================\r\n");

    dwt_delay_init(); 
    tph_gpio_init();
    bk_motor_gpio_config_init();

    // 构建纯品红爱心
    build_pure_magenta_heart();

    tph_power_on(); 
    rtos_delay_milliseconds(100); 

    // 使能马达
    GPIO_UP(TPH_MOT_MS1); GPIO_UP(TPH_MOT_MS2); GPIO_UP(TPH_MOT_MS3);
    GPIO_UP(TPH_MOT_SLEEP);
    print_delay_us(100);
    GPIO_UP(TPH_MOT_RES);
    GPIO_DOWN(TPH_MOT_EN); 

    rtos_delay_milliseconds(50); 

    GPIO_UP(PAPER_MOT_MS1); GPIO_UP(PAPER_MOT_MS2); GPIO_UP(PAPER_MOT_MS3);
    GPIO_UP(PAPER_MOT_SLEEP);
    print_delay_us(100);
    GPIO_UP(PAPER_MOT_RES);
    GPIO_DOWN(PAPER_MOT_EN); 

    rtos_delay_milliseconds(10);

    // 扫掠 6 行，拼接爱心
    for (uint32_t row = 0; row < 6; row++) {
        STEP1_LOGI("Printing Pass %d/6...\r\n", row + 1);

        sweep_pure_m_line(row);

        paper_advance_one_line(2920); 

        carriage_return_50mm_home_icon(1222);
    }

    paper_advance_one_line(5000); 

    GPIO_UP(TPH_MOT_EN);   GPIO_DOWN(TPH_MOT_SLEEP);
    GPIO_UP(PAPER_MOT_EN); GPIO_DOWN(PAPER_MOT_SLEEP);
    tph_power_off();

    STEP1_LOGI("==================================================\r\n");
    STEP1_LOGI("  STEP 1 TEST COMPLETED!                          \r\n");
    STEP1_LOGI("==================================================\r\n");
}


#define BLOCK_LOGI(...) printf("[BLOCK_TEST] " __VA_ARGS__)

// ============================================================================
// Bench build: no legacy per-D strobes, even through the icon renderer.
static __IRAM_SEC void tph_fire_column_with_address_timing(const TphTestColumn_t *col_data,
                                                         TphAddressTiming timing)
{
    (void)timing;
    tph_fire_one_column(col_data);
}

// Bench build only. Never enable the boost or heater in this test.
enum { SLOT_CYCLES = 252, LOW_CYCLES = 184 };
typedef struct {
    uint32_t a[7], data[4][6];
} ScopeAddress;
static ScopeAddress wave[26];
static uint32_t falls[104], rises[104];
static volatile uint8_t strobes[104];
static bool bench_ready, mask_irqs, counter_failed, latch_failed;

static void prepare_wave(const TphTestColumn_t *col)
{
    for (unsigned a = 0; a < 25; ++a) {
        for (unsigned i = 0; i < 7; ++i)
            wave[a].a[i] = ((TPH_ADDR_TABLE[a] >> i) & 1u) << 1;
        for (unsigned s = 0; s < 4; ++s) {
            unsigned bit = 2 * (s * 25 + a);
            const uint8_t *planes[] = {col->c_data, col->m_data, col->y_data};
            for (unsigned d = 0; d < 6; ++d)
                wave[a].data[s][d] = ((planes[d/2][bit/8] >> (bit%8 + d%2)) & 1u) << 1;
        }
    }
}

// End the last address with a zero-data update at address 0.
// This is a synthetic boundary, not an observed heater turn-off.
static void prepare_tail(void)
{
    wave[25] = (ScopeAddress){0};
    memcpy(wave[25].a, wave[0].a, sizeof(wave[0].a));
}

// Same output register encoding as GPIO_UP/DOWN. Avoid a data-dependent
// number of writes. Timestamps are software observations after DSB.
#define WAVE_WRITE(pin, value) (*(volatile uint32_t *)(SOC_AON_GPIO_REG_BASE + 4u*(pin)) = (value))
#define WAVE_WAIT(when) do { \
    unsigned limit = 128; \
    while ((int32_t)(DWT_CYCCNT - (when)) < 0) { \
        if (!--limit) goto stalled; \
    } \
} while (0)
#define WAVE_SECTION(k, pin) do { \
    const uint32_t *v = w->data[k]; \
    WAVE_WRITE(PIN_TPH_D1,v[0]); WAVE_WRITE(PIN_TPH_D2,v[1]); \
    WAVE_WRITE(PIN_TPH_D3,v[2]); WAVE_WRITE(PIN_TPH_D4,v[3]); \
    WAVE_WRITE(PIN_TPH_D5,v[4]); WAVE_WRITE(PIN_TPH_D6,v[5]); \
    WAVE_WAIT(deadline); \
    GPIO_DOWN(pin); \
    __asm volatile("dsb" ::: "memory"); \
    uint32_t t = DWT_CYCCNT; \
    ++strobes[4*a+k]; \
    falls[4*a+k] = t; \
    WAVE_WAIT(t + LOW_CYCLES); \
    GPIO_UP(pin); \
    __asm volatile("dsb" ::: "memory"); \
    rises[4*a+k] = DWT_CYCCNT; \
    deadline += SLOT_CYCLES; \
} while (0)

__attribute__((section(".itcm"), noinline)) void tph_fire_one_column(const TphTestColumn_t *col_data)
{
    if (!bench_ready || !col_data || counter_failed) return;
    prepare_wave(col_data);
    prepare_tail();
    for (unsigned i = 0; i < 104; ++i) strobes[i] = 0;
    GPIO_DOWN(PIN_TPH_CE);
    uint32_t saved;
    __asm volatile("mrs %0, primask" : "=r"(saved) :: "memory");
    if (mask_irqs) __asm volatile("cpsid i" ::: "memory");
    GPIO_UP(PIN_SCOPE_TRIGGER);
    uint32_t deadline = DWT_CYCCNT + SLOT_CYCLES;
    for (unsigned a = 0; a < 26; ++a) {
        const ScopeAddress *w = &wave[a];
        WAVE_WRITE(PIN_TPH_A1,w->a[0]); WAVE_WRITE(PIN_TPH_A2,w->a[1]);
        WAVE_WRITE(PIN_TPH_A3,w->a[2]); WAVE_WRITE(PIN_TPH_A4,w->a[3]);
        WAVE_WRITE(PIN_TPH_A5,w->a[4]); WAVE_WRITE(PIN_TPH_A6,w->a[5]);
        WAVE_WRITE(PIN_TPH_A7,w->a[6]);
        WAVE_SECTION(0, PIN_TPH_S1);
        WAVE_SECTION(1, PIN_TPH_S2);
        WAVE_SECTION(2, PIN_TPH_S3);
        WAVE_SECTION(3, PIN_TPH_S4);
    }
    goto finish;
stalled:
    counter_failed = true;
finish:
    GPIO_DOWN(PIN_TPH_CE);
    GPIO_DOWN(PIN_SCOPE_TRIGGER);
    __asm volatile("dsb\n msr primask, %0" :: "r"(saved) : "memory");
}
#undef WAVE_WAIT
// One entry per scan, carriage column and (section,address).
// A change of row parity moves the carriage column by at most one.
// Three recursive displacements plus the initial move need +/-4 columns.
enum { BASE = 48, SCANS = 53, REACH = 4, WINDOW = 9, GROUPS = 100 };
typedef struct {
    uint8_t used[SCANS][GROUPS]; // 0 empty, 1..6 domain, 7 reserved
    uint8_t pending[BASE][GROUPS];
} AbColumn;
static AbColumn ring[WINDOW];
static int origin[SCANS], physical[GROUPS][2];
static unsigned requested, placed, conflicts, unresolved, extra, multi;

static int group_of(int row)
{
    unsigned slot = map_row_slot[row];
    return (slot % 4)*25 + slot/4;
}

static bool relocate(int x, int y, int color, int depth, int avoid)
{
    // Try free groups first, then displace a previously assigned dot.
    for (int displace = 0; displace <= (depth > 0); ++displace) {
        for (int scan = BASE-1; scan >= 0; --scan) {
            int row = y-origin[scan];
            if (row < 0 || row >= 200 || scan == avoid) continue;
            int group = group_of(row), d = 2*color + map_row_pair_bit[row];
            int col = x + (int)heart_domain_delay_columns(d);
            uint8_t *cell = &ring[col%WINDOW].used[scan][group];
            int old = *cell - 1;
            if (old < 0) {
                *cell = d+1;
                return true;
            }
            if (!displace || old == 6) continue;
            *cell = 7;
            if (relocate(col-(int)heart_domain_delay_columns(old),
                         origin[scan]+physical[group][old%2], old/2, depth-1, scan)) {
                *cell = d+1;
                return true;
            }
            *cell = old+1;
        }
    }
    return false;
}

static void plan_column(int col)
{
    AbColumn *buf = &ring[col%WINDOW];
    for (int s = 0; s < BASE; ++s) {
        for (int g = 0; g < GROUPS; ++g) {
            unsigned mask = buf->pending[s][g];
            if (!mask) continue;
            for (int d = 0; d < 6; ++d) {
                if (!(mask & (1u<<d))) continue;
                int x = col-(int)heart_domain_delay_columns(d);
                int y = origin[s]+physical[g][d%2];
                if (relocate(x,y,d/2,3,-1)) continue;
                // Extra sweeps take place before the first feed, at origin 0.
                if (y < 200) {
                    int alt = 2*(d/2)+map_row_pair_bit[y];
                    int xx = x+(int)heart_domain_delay_columns(alt);
                    int t = BASE;
                    for (; t < SCANS; ++t) {
                        uint8_t *cell = &ring[xx%WINDOW].used[t][group_of(y)];
                        if (!*cell) { *cell = alt+1; break; }
                    }
                    if (t < SCANS) continue;
                }
                ++unresolved;
            }
        }
    }
}

typedef struct {
    unsigned cols, active, min_low, max_low, over, intervals, max_dt;
    unsigned low_count[4], dt_count[4], max_gap, all_four;
    uint64_t low_total[4], dt_total[4];
} AbStats;
static AbStats ab[2];

// Keep CE low. Reproduce the old active-bit D/S sequence and address
// pause only. No software timing result here measures deposited energy.
static __attribute__((section(".itcm"),noinline)) void replay_serial(void)
{
    GPIO_DOWN(PIN_TPH_CE);
    for (unsigned a = 0; a < 25; ++a) {
        for (unsigned b = 0; b < 7; ++b)
            WAVE_WRITE(a_pins[b], wave[a].a[b]);
        for (unsigned k = 0; k < 4; ++k) {
            for (unsigned d = 0; d < 6; ++d) {
                if (!wave[a].data[k][d]) { GPIO_DOWN(d_pins[d]); continue; }
                GPIO_UP(d_pins[d]);
                GPIO_DOWN(s_pins[k]);
                __asm volatile("dsb" ::: "memory");
                falls[4*a+k] = DWT_CYCCNT;
                ++strobes[4*a+k];
                print_delay_us(2);
                GPIO_DOWN(d_pins[d]);
                print_delay_us(1);
                GPIO_UP(s_pins[k]);
                __asm volatile("dsb" ::: "memory");
                rises[4*a+k] = DWT_CYCCNT;
            }
        }
        print_delay_us(20);
    }
}

static void probe(unsigned mode, const TphTestColumn_t *col)
{
    AbStats *r = &ab[mode];
    ++r->cols;
    if (!mode) {
        tph_fire_one_column(col);
        if (counter_failed) return;
    } else {
        prepare_wave(col);
        for (unsigned i=0; i<104; ++i) strobes[i]=0;
        replay_serial();
    }
    for (unsigned i=0; i<100; ++i) {
        unsigned bits = 0;
        for (unsigned d=0; d<6; ++d) bits += wave[i/4].data[i%4][d] != 0;
        if (strobes[i] != (mode ? bits : 1u) || (mode && bits>1)) latch_failed=true;
        if (!bits) continue;
        ++r->active;
        unsigned low = rises[i]-falls[i];
        r->low_total[i%4] += low;
        ++r->low_count[i%4];
        if (low < r->min_low) r->min_low=low;
        if (low > r->max_low) r->max_low=low;
        // Only count actual adjacent updates. B skips empty groups.
        if (i<96 && strobes[i+4]) {
            unsigned dt = falls[i+4]-falls[i];
            r->dt_total[i%4] += dt;
            ++r->dt_count[i%4];
            ++r->intervals;
            if (dt>1056) ++r->over;
            if (dt>r->max_dt) r->max_dt=dt;
        }
    }
    // Include only complete quartets with adjacent updates on all four S lines.
    for (unsigned i=0; i<96; i+=4) {
        unsigned lo=~0u, hi=0, k=0;
        for (; k<4; ++k) {
            if (!strobes[i+k] || !strobes[i+k+4]) break;
            unsigned dt=falls[i+k+4]-falls[i+k];
            if (dt<lo) lo=dt;
            if (dt>hi) hi=dt;
        }
        if (k==4) {
            ++r->all_four;
            if (hi-lo>r->max_gap) r->max_gap=hi-lo;
        }
    }
}

static void load_a(int col)
{
    AbColumn *buf = &ring[col%WINDOW];
    memset(buf,0,sizeof(*buf));
    for (int s=0; s<BASE; ++s) {
        TphTestColumn_t data;
        render_interlaced_heart_column(s,col,&data);
        for (int g=0; g<GROUPS; ++g) {
            int shift = 2*(g%4), j = g/4;
            unsigned mask = ((data.c_data[j]>>shift)&3u) |
                            (((data.m_data[j]>>shift)&3u)<<2) |
                            (((data.y_data[j]>>shift)&3u)<<4);
            if (!mask) continue;
            unsigned d = __builtin_ctz(mask);
            buf->used[s][g] = d+1;
            buf->pending[s][g] = mask & (mask-1);
            unsigned more = __builtin_popcount(mask)-1;
            multi += more != 0;
            conflicts += more;
            requested += more+1;
        }
        if (col%32==16) probe(0,&data);
    }
}

static void emit_b(int col)
{
    for (int t=0; t<SCANS; ++t) {
        int s = (t+BASE)%SCANS;
        TphTestColumn_t data = {0};
        uint8_t *planes[] = {data.c_data,data.m_data,data.y_data};
        for (int g=0; g<GROUPS; ++g) {
            int d = ring[col%WINDOW].used[s][g]-1;
            if (d<0) continue;
            if (d>=6) { latch_failed=true; return; }
            planes[d/2][g/4] |= 1u<<(2*(g%4)+d%2);
            ++placed;
            extra += s>=BASE;
        }
        if (col%32==16) probe(1,&data);
    }
}

static void heart_ab(void)
{
    build_real_icon_image();
    for (unsigned d=0; d<6; d+=2)
        if (heart_domain_delay_columns(d)!=heart_domain_delay_columns(d+1)+1) {
            latch_failed=true;
            return;
        }
    requested=placed=conflicts=unresolved=extra=multi=0;
    memset(ab,0,sizeof(ab));
    ab[0].min_low=ab[1].min_low=~0u;
    for (int s=0; s<BASE; ++s) origin[s]=s/8*200+heart_scan_shift(s%8,true);
    for (int n=0; n<200; ++n) physical[group_of(n)][map_row_pair_bit[n]]=n;
    mask_irqs=false;
    for (int i=0; i<HEART_SCAN_COLUMNS+2*REACH; ++i) {
        if (i<HEART_SCAN_COLUMNS) load_a(i);
        if (i>=REACH && i<HEART_SCAN_COLUMNS+REACH) plan_column(i-REACH);
        if (i>=2*REACH) emit_b(i-2*REACH);
        if (counter_failed || latch_failed) return;
        rtos_delay_milliseconds(1);
    }
    TPH_LOGI("AB_MAP A=%u B=%u multi_A=%u reassign=%u extra=%u unresolved=%u\r\n",
             requested,placed,multi,conflicts,extra,unresolved);
    if (unresolved || requested!=placed || requested!=1894339u) latch_failed=true;
    for (unsigned mode=0; mode<2; ++mode) {
        AbStats *r=&ab[mode];
        unsigned low[4], dt[4];
        for (int k=0; k<4; ++k) {
            low[k]=r->low_count[k] ? (unsigned)(r->low_total[k]/r->low_count[k]) : 0;
            dt[k]=r->dt_count[k] ? (unsigned)(r->dt_total[k]/r->dt_count[k]) : 0;
        }
        TPH_LOGI("AB_S %c mean_low=%u,%u,%u,%u mean_adj=%u,%u,%u,%u quartets=%u max_gap=%u\r\n",
                 'A'+mode,low[0],low[1],low[2],low[3],dt[0],dt[1],dt[2],dt[3],r->all_four,r->max_gap);
        TPH_LOGI("AB_TIME %c cols=%u active=%u low_min=%u low_max=%u adjacent=%u over1056=%u max_dt=%u\r\n",
                 'A'+mode,r->cols,r->active,r->min_low,r->max_low,r->intervals,r->over,r->max_dt);
    }
}

#undef WAVE_WRITE
#undef WAVE_SECTION
void tph_dwt_bench(void)
{
    bk_motor_gpio_config_init();
    bk_motor_boost_power(0);
    tph_gpio_init();
    GPIO_DOWN(PIN_TPH_ENABLE);
    GPIO_DOWN(PIN_VDD15V_EN);
    TPH_LOGI("HEART_AB_V4 sample_stride=32 CE=off heat=off boost=off motion=off slot=252 target=1008 units=cycles\r\n");
    // AP frequency voting goes through the mailbox. Check actual active
    // cycle rate against an independent clock instead of the AP vote cache.
    int vote = bk_pm_module_vote_cpu_freq(PM_DEV_ID_DEFAULT, PM_CPU_FRQ_480M);
    rtos_delay_milliseconds(20);
    uint64_t start_us = bk_aon_rtc_get_us();
    uint32_t start = DWT_CYCCNT;
    for (unsigned i = 0; i < 2000000 && DWT_CYCCNT - start < 4800000u; ++i) {}
    uint32_t cycles = DWT_CYCCNT - start;
    uint64_t elapsed = bk_aon_rtc_get_us() - start_us;
    unsigned mhz = elapsed ? (unsigned)(cycles / elapsed) : 0;
    TPH_LOGI("DWT_CLOCK vote=%d cycles=%u elapsed_us=%u approx_mhz=%u\r\n",
             vote, cycles, (unsigned)elapsed, mhz);
    if (cycles < 4800000u || mhz < 456 || mhz > 504) {
        TPH_LOGE("DWT_END clock_check_failed\r\n");
        return;
    }
    GPIO_UP(PIN_VL_ENABLE);
    rtos_delay_milliseconds(20);
    bench_ready = true;
    heart_ab();
    bench_ready = false;
    GPIO_DOWN(PIN_TPH_CE);
    for (unsigned i = 0; i < 4; ++i) GPIO_DOWN(s_pins[i]);
    for (unsigned i = 0; i < 6; ++i) GPIO_DOWN(d_pins[i]);
    for (unsigned i = 0; i < 7; ++i) GPIO_DOWN(a_pins[i]);
    GPIO_DOWN(PIN_VL_ENABLE);
    TPH_LOGI("DWT_END status=%s\r\n", counter_failed ? "counter_timeout" : latch_failed ? "latch_error" : "complete");
}

enum {
    OFFSET_TEST_COLUMNS = 1180,
    OFFSET_TEST_MARGIN = 20,
    OFFSET_TEST_CELL_COLUMNS = 285,
    OFFSET_TEST_INK_COLUMNS = 225,
    OFFSET_TEST_RAMP_STEPS = 200,
    OFFSET_TEST_STEP_PER_COLUMN = 6,
    OFFSET_TEST_FEED_STEPS = 628,
    OFFSET_TEST_RETURN_STEPS = 2 * OFFSET_TEST_RAMP_STEPS + OFFSET_TEST_COLUMNS * OFFSET_TEST_STEP_PER_COLUMN
};

static bool offset_test_column_has_ink(uint32_t column, bool second_pass)
{
    if (column < OFFSET_TEST_MARGIN) return false;
    const unsigned offset = column - OFFSET_TEST_MARGIN;
    const unsigned cell = offset / OFFSET_TEST_CELL_COLUMNS;
    if (cell >= 4 || offset % OFFSET_TEST_CELL_COLUMNS >= OFFSET_TEST_INK_COLUMNS) return false;

    // Left to right: pass 1, pass 2, both passes, pass 1.
    return second_pass ? cell == 1 || cell == 2 : cell != 1;
}

static void sweep_cyan_offset_test(bool second_pass)
{
    const TphTestColumn_t blank = {0};
    TphTestColumn_t full = {0};
    memset(full.c_data, 0xFF, sizeof(full.c_data));

    GPIO_UP(TPH_MOT_DIR);
    print_delay_us(20);
    for (unsigned step = 0; step < OFFSET_TEST_RAMP_STEPS; ++step) {
        const unsigned delay = 1000 - (700 * step / OFFSET_TEST_RAMP_STEPS);
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }

    for (uint32_t col = 0; col < OFFSET_TEST_COLUMNS; ++col) {
        tph_fire_one_column(offset_test_column_has_ink(col, second_pass) ? &full : &blank);
        for (unsigned step = 0; step < OFFSET_TEST_STEP_PER_COLUMN; ++step) {
            GPIO_UP(TPH_MOT_STEP);
            print_delay_us(4);
            GPIO_DOWN(TPH_MOT_STEP);
            print_delay_us(300);
        }
    }

    for (unsigned step = 0; step < OFFSET_TEST_RAMP_STEPS; ++step) {
        const unsigned delay = 300 + (700 * step / OFFSET_TEST_RAMP_STEPS);
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }
}

static void return_from_cyan_offset_test(void)
{
    GPIO_DOWN(TPH_MOT_DIR);
    print_delay_us(20);
    for (unsigned step = 0; step < OFFSET_TEST_RETURN_STEPS; ++step) {
        const unsigned remaining = OFFSET_TEST_RETURN_STEPS - 1 - step;
        const unsigned ramp_step = step < remaining ? step : remaining;
        const unsigned delay = ramp_step < 400 ? 800 - 600 * ramp_step / 400 : 200;
        GPIO_UP(TPH_MOT_STEP);
        print_delay_us(4);
        GPIO_DOWN(TPH_MOT_STEP);
        print_delay_us(delay);
    }
}

// ============================================================================
// 【测试入口】青色进纸位移和重叠参照
// ============================================================================
void print_magenta_vs_yellow_demo(void) {
    BLOCK_LOGI("==================================================\r\n");
    BLOCK_LOGI("   STARTING CYAN FEED REFERENCE TEST    \r\n");
    BLOCK_LOGI("==================================================\r\n");

    BLOCK_LOGI("CYAN_FEED_REF order=P1,P2,BOTH,P1 nozzles=200 feed_steps=%u x_return_steps=%u paper_ms3_gpio=%u\r\n",
               (unsigned)OFFSET_TEST_FEED_STEPS, (unsigned)OFFSET_TEST_RETURN_STEPS,
               (unsigned)PAPER_MOT_MS3);

    dwt_delay_init(); 
    tph_gpio_init();
    bk_motor_gpio_config_init();

    tph_power_on(); 
    rtos_delay_milliseconds(100); 

    GPIO_UP(TPH_MOT_MS1); GPIO_UP(TPH_MOT_MS2); GPIO_UP(TPH_MOT_MS3);
    GPIO_UP(TPH_MOT_SLEEP);
    print_delay_us(100);
    GPIO_UP(TPH_MOT_RES);
    GPIO_DOWN(TPH_MOT_EN); 

    rtos_delay_milliseconds(50); 

    GPIO_UP(PAPER_MOT_MS1); GPIO_UP(PAPER_MOT_MS2); GPIO_UP(PAPER_MOT_MS3);
    GPIO_UP(PAPER_MOT_SLEEP);
    print_delay_us(100);
    GPIO_UP(PAPER_MOT_RES);
    GPIO_DOWN(PAPER_MOT_EN); 

    rtos_delay_milliseconds(10);

    BLOCK_LOGI("CYAN_FEED_REF_PASS pass=1\r\n");
    sweep_cyan_offset_test(false);
    return_from_cyan_offset_test();
    paper_advance_one_line(OFFSET_TEST_FEED_STEPS);

    BLOCK_LOGI("CYAN_FEED_REF_PASS pass=2\r\n");
    sweep_cyan_offset_test(true);
    return_from_cyan_offset_test();

    paper_advance_one_line(5000); 

    GPIO_UP(TPH_MOT_EN);   GPIO_DOWN(TPH_MOT_SLEEP);
    GPIO_UP(PAPER_MOT_EN); GPIO_DOWN(PAPER_MOT_SLEEP);
    tph_power_off();

    BLOCK_LOGI("==================================================\r\n");
    BLOCK_LOGI("      COLOR BLOCK TEST PRINTED COMPLETED!         \r\n");
    BLOCK_LOGI("==================================================\r\n");
}
