/* cc -std=c99 -Wall -Werror tests/u5_feed_mock.c -o /tmp/u5 && /tmp/u5 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef int gpio_id_t;
typedef struct {int io_mode,pull_mode,func_mode;} gpio_config_t;
enum {BK_OK=0, GPIO_INPUT_ENABLE, GPIO_OUTPUT_ENABLE, GPIO_PULL_UP_EN,
      GPIO_PULL_DISABLE, GPIO_SECOND_FUNC_DISABLE};
enum {PIN_VDD15V_EN=13, PIN_BK_SYNC_OUT=1, PIN_POWER_KEY=40,
      TPH_MOT_EN=49, TPH_MOT_SLEEP=26, TPH_MOT_RES=21,
      PAPER_MOT_EN=44,PAPER_MOT_STEP=18,PAPER_MOT_DIR=55,
      PAPER_MOT_MS1=46,PAPER_MOT_MS2=47,PAPER_MOT_MS3=17,
      PAPER_MOT_RES=53,PAPER_MOT_SLEEP=54,PAPER_MOT_nFA=45};
static int u5_shutdown,pin[64],mode,edges,brief,boosts;
#define os_printf printf
#define gpio_dev_unmap(p) ((void)(p))
#define bk_gpio_driver_init() ((void)0)
static unsigned vm,hold;
static void rtos_delay_milliseconds(int n){
    if(n==20){assert(pin[13] && pin[44] && !edges);vm+=20;}
    if(n==10){assert(pin[13] && !pin[44] && !pin[18]);hold+=10;}
}
#define delay_us(n) ((void)(n))
static int bk_gpio_set_config(int p, gpio_config_t *cfg){
    assert(cfg->io_mode==(p==45?GPIO_INPUT_ENABLE:GPIO_OUTPUT_ENABLE));
    return mode==4 && p==17 ? -1:0;
}
static int bk_gpio_get_output(int p){return pin[p];}
static int bk_gpio_get_input(int p){
    if(p==40) return !(mode==7 && vm==200) && !(mode==8 && hold==110) && !(mode==3 && edges==800);
    assert(p==45);
    if(mode==1 && edges>=12) return 0;
    if(mode==2 && edges==5 && brief++==0) return 0;
    return mode!=5;
}
static int bk_gpio_set_output_value(int p,int v){
    if(p==18 && v){
        assert(pin[13] && pin[49] && !pin[26] && !pin[21] && pin[1]);
        assert(!pin[44] && pin[54] && pin[53] && !pin[55] && !pin[18]);
        assert(pin[46] && pin[47] && pin[17]);
        if(mode==6) return -1;
        ++edges;
    }
    pin[p]=v; return 0;
}
#define bk_gpio_set_output_high(p) bk_gpio_set_output_value(p,1)
#define bk_gpio_set_output_low(p) bk_gpio_set_output_value(p,0)
static void bk_motor_boost_power(int v){pin[13]=v; boosts+=v;}
static void bk_motor_set_state(int motor,int on){
    assert(!motor && on);pin[44]=0;pin[54]=pin[53]=1;
}
#include "../ap/app_bluetooth/gatt/printer/u5_feed_test.h"
int main(void){
    int expected[]={2340,12,2340,800,0,0,0,0,0};
    for(mode=0;mode<9;mode++){
        memset(pin,0,sizeof pin); vm=hold=edges=brief=boosts=0;
        u5_feed_test();
        if(mode==0) assert(vm==10000 && hold==2020);
        assert(edges==expected[mode]);
        assert(!pin[13] && !pin[18] && pin[44] && !pin[54] && !pin[53]);
        assert(boosts==(mode==4?0:mode==0||mode==2||mode==3?2:1));
    }
}
