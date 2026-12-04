#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <components/bluetooth/bk_dm_bluetooth_types.h>
#include <components/bluetooth/bk_dm_gap_ble_types.h>
#include <components/bluetooth/bk_dm_gap_ble.h>
#include <components/bluetooth/bk_dm_gatts.h>
#include <components/log.h>
#include <components/system.h>

#define APP_ID 0
#define ADV_INSTANCE 0
#define CONTROL_OVERHEAD 14
#define CONTROL_MAX_PAYLOAD 24
#define STATUS_FRAME_MTU (CONTROL_OVERHEAD + 10 + 3)
#define GATT_BUFFER_SIZE 512

enum { SERVICE, NOTIFY, NOTIFY_CCCD, WRITE, EXTRA, EXTRA_CCCD, ATTR_COUNT };

/* Match the dual-chip DN20 service and keep this project independent. */
#define UUID16(id) { .len = BK_UUID_LEN_16, .uuid.uuid16 = (id) }
#define DN20_UUID(id) { .len = BK_UUID_LEN_128, .uuid.uuid128 = { \
    0xFB, 0x34, 0x9B, 0x5F, 0x80, 0, 0, 0x10, 0, 0, 0, 0, (id), 0xFF, 0, 0 } }
#define CHARACTERISTIC(id, buf, prop_bits, perm_bits) { \
    .att_desc = { .attr_type = UUID16(BK_GATT_UUID_CHAR_DECLARE), \
        .attr_content = DN20_UUID(id), .value = { sizeof(buf), sizeof(buf), (buf) }, \
        .prop = (prop_bits), .perm = (perm_bits) }, .attr_control = { .auto_rsp = BK_GATT_RSP_BY_APP } }
#define CCCD(buf) { \
    .att_desc = { .attr_type = UUID16(BK_GATT_UUID_CHAR_CLIENT_CONFIG), \
        .value = { sizeof(buf), sizeof(buf), (buf) }, .perm = BK_GATT_PERM_READ | BK_GATT_PERM_WRITE }, \
    .attr_control = { .auto_rsp = BK_GATT_RSP_BY_APP } }

static uint8_t s_notify_value[GATT_BUFFER_SIZE], s_write_value[GATT_BUFFER_SIZE];
static uint8_t s_notify_cccd[2], s_extra_cccd[2];
static const bk_gatts_attr_db_t s_attributes[ATTR_COUNT] = {
    [SERVICE] = { .att_desc = { .attr_type = UUID16(BK_GATT_UUID_PRI_SERVICE), .attr_content = DN20_UUID(0) } },
    [NOTIFY] = CHARACTERISTIC(1, s_notify_value, BK_GATT_CHAR_PROP_BIT_READ | BK_GATT_CHAR_PROP_BIT_NOTIFY, BK_GATT_PERM_READ),
    [NOTIFY_CCCD] = CCCD(s_notify_cccd),
    [WRITE] = CHARACTERISTIC(2, s_write_value, BK_GATT_CHAR_PROP_BIT_WRITE | BK_GATT_CHAR_PROP_BIT_WRITE_NR, BK_GATT_PERM_WRITE),
    [EXTRA] = CHARACTERISTIC(3, s_notify_value, BK_GATT_CHAR_PROP_BIT_READ | BK_GATT_CHAR_PROP_BIT_NOTIFY, BK_GATT_PERM_READ),
    [EXTRA_CCCD] = CCCD(s_extra_cccd),
};

static uint16_t s_handles[ATTR_COUNT];
static bk_gatt_if_t s_interface;
static uint16_t s_conn_id, s_notify_mtu;
static bool s_connected;
static uint8_t s_mac[6];
static char s_name[12];
static uint8_t s_adv[31];
static uint8_t s_adv_len;

static bool ble_ok(const char *stage, int result)
{
    if (result == 0) return true;
    BK_LOGE("SINGLE_BLE", "stage=%s error=%d\r\n", stage, result);
    return false;
}

static void start_advertising(void)
{
    const bk_ble_gap_ext_adv_t instance = { .instance = ADV_INSTANCE };
    (void)ble_ok("adv_start", bk_ble_gap_adv_start(1, &instance));
}

static void gap_event(bk_ble_gap_cb_event_t event, bk_ble_gap_cb_param_t *param)
{
    switch (event) {
    case BK_BLE_GAP_EXT_ADV_PARAMS_SET_COMPLETE_EVT:
        if (ble_ok("adv_params_complete", param->adv_params_set.status)) {
            BK_LOGE("SINGLE_BLE", "ADV_PARAMS_READY\r\n");
            (void)ble_ok("adv_data", bk_ble_gap_set_adv_data_raw(ADV_INSTANCE, s_adv_len, s_adv));
        }
        break;
    case BK_BLE_GAP_EXT_ADV_DATA_RAW_SET_COMPLETE_EVT:
        if (ble_ok("adv_data_complete", param->adv_data_raw_set.status)) {
            BK_LOGE("SINGLE_BLE", "ADV_DATA_READY\r\n");
            (void)ble_ok("scan_response", bk_ble_gap_set_scan_rsp_data_raw(ADV_INSTANCE, s_adv_len - 7, s_adv + 7));
        }
        break;
    case BK_BLE_GAP_EXT_SCAN_RSP_DATA_RAW_SET_COMPLETE_EVT:
        if (ble_ok("scan_response_complete", param->scan_rsp_data_raw_set.status)) start_advertising();
        break;
    case BK_BLE_GAP_EXT_ADV_START_COMPLETE_EVT:
        if (ble_ok("adv_start_complete", param->adv_start.status))
            BK_LOGE("SINGLE_BLE", "ADV_READY name=%s service=FF00\r\n", s_name);
        break;
    default:
        break;
    }
}

static void configure_advertising(void)
{
    const bk_ble_gap_ext_adv_params_t params = {
        .type = BK_BLE_GAP_SET_EXT_ADV_PROP_LEGACY_IND,
        .interval_min = 120, .interval_max = 160,
        .channel_map = BK_ADV_CHNL_ALL, .own_addr_type = BLE_ADDR_TYPE_PUBLIC,
        .filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY,
        .primary_phy = BK_BLE_GAP_PRI_PHY_1M, .secondary_phy = BK_BLE_GAP_PHY_1M,
    };
    if (!ble_ok("name", bk_ble_gap_set_device_name(s_name))) return;
    (void)ble_ok("adv_params", bk_ble_gap_set_adv_params(ADV_INSTANCE, &params));
}

static void notify_frame(uint8_t category, uint8_t command, uint8_t type,
                         const void *payload, uint8_t length)
{
    if (!s_connected || !(s_notify_cccd[0] & 1) || length > CONTROL_MAX_PAYLOAD) return;
    uint16_t total = CONTROL_OVERHEAD + length;
    if (total > s_notify_mtu - 3) {
        BK_LOGE("SINGLE_BLE", "notify_requires_mtu=%u current=%u\r\n", total + 3U, s_notify_mtu);
        return;
    }

    uint8_t frame[CONTROL_OVERHEAD + CONTROL_MAX_PAYLOAD] = { 0x1D, 0, 5 + length, 0, category, command, type, length, 0 };
    if (length) memcpy(frame + 9, payload, length);
    frame[total - 1] = 0x1E;
    (void)ble_ok("notify", bk_ble_gatts_send_indicate(s_interface, s_conn_id, s_handles[NOTIFY], total, frame, false));
}

static void report_status(uint8_t command, uint8_t type)
{
    /* Base DN20 status layout. No paper, battery or ink telemetry in this step. */
    static const uint8_t status[] = { 0, 0, 0, 0, 98, 1, 20, 0, 0, 0 };
    notify_frame(6, command, type, status, sizeof(status));
}

static bk_gatt_status_t handle_control(const uint8_t *frame, uint16_t length)
{
    if (!frame || length < CONTROL_OVERHEAD || frame[0] != 0x1D ||
        frame[length - 1] != 0x1E || frame[6] != 1)
        return BK_GATT_INVALID_PDU;

    uint16_t body = frame[2] | ((uint16_t)frame[3] << 8);
    uint16_t payload = frame[7] | ((uint16_t)frame[8] << 8);
    if (body != length - 9 || payload != length - CONTROL_OVERHEAD)
        return BK_GATT_INVALID_ATTR_LEN;

    const uint8_t category = frame[4], command = frame[5];
    BK_LOGE("SINGLE_BLE", "QUERY cat=%02x sub=%02x\r\n", category, command);
    if (category == 1 && command == 2) {
        static const char serial[] = "DN20-M0333N-001";
        notify_frame(category, command, 2, serial, sizeof(serial));
    } else if (category == 1 && command == 7) {
        static const uint8_t versions[] = {
            1, 5, 0, 'V','1','.','2',0, 2, 5, 0, 'V','1','.','0',0, 3, 5, 0, 'V','1','.','0',0
        };
        notify_frame(category, command, 2, versions, sizeof(versions));
    } else if (category == 1 && command == 8) {
        uint8_t mac[] = {s_mac[5], s_mac[4], s_mac[3], s_mac[2], s_mac[1], s_mac[0]};
        notify_frame(category, command, 2, mac, sizeof(mac));
    } else if (category == 6 && command == 1) {
        report_status(1, 2);
    } else if (category == 6 && command == 3) {
        const uint8_t unavailable = 1;
        notify_frame(category, command, 2, &unavailable, 1);
    } else if (category == 6 && (command == 4 || command == 8)) {
        return BK_GATT_REQ_NOT_SUPPORTED;
    } else {
        /* Keep the dual-chip handshake's empty acknowledgement for optional settings. */
        notify_frame(category, command, 2, NULL, 0);
    }
    return BK_GATT_OK;
}

static void handle_write(const struct gatts_write_evt_param *write)
{
    bk_gatt_status_t status = BK_GATT_REQ_NOT_SUPPORTED;
    bool subscribed = false;
    if (write->is_prep || write->offset != 0) {
        status = BK_GATT_INVALID_OFFSET;
    } else if (write->handle == s_handles[NOTIFY_CCCD] || write->handle == s_handles[EXTRA_CCCD]) {
        status = BK_GATT_INVALID_ATTR_LEN;
        if (write->value && write->len == 2) {
            status = BK_GATT_REQ_NOT_SUPPORTED;
            if (write->value[0] <= 1 && write->value[1] == 0) {
                const bool primary = write->handle == s_handles[NOTIFY_CCCD];
                uint8_t *cccd = primary ? s_notify_cccd : s_extra_cccd;
                memcpy(cccd, write->value, 2);
                status = BK_GATT_OK;
                subscribed = primary && cccd[0];
            }
        }
    } else if (write->handle == s_handles[WRITE] || write->handle == s_handles[WRITE] + 1) {
        status = handle_control(write->value, write->len);
    }
    if (write->need_rsp) {
        /* Beken uses the attribute handle even for an empty write response. */
        bk_gatt_rsp_t response = { .attr_value.handle = write->handle };
        (void)ble_ok("write_response", bk_ble_gatts_send_response(s_interface, write->conn_id, write->trans_id, status, &response));
    }
    if (subscribed) {
        BK_LOGE("SINGLE_BLE", "FF01_SUBSCRIBED\r\n");
        if (s_notify_mtu >= STATUS_FRAME_MTU) report_status(2, 1);
    }
}

static void handle_read(const struct gatts_read_evt_param *read)
{
    bk_gatt_rsp_t response = { .attr_value.handle = read->handle };
    bk_gatt_status_t status = BK_GATT_OK;
    if (read->offset != 0) {
        status = BK_GATT_INVALID_OFFSET;
    } else if (read->handle == s_handles[NOTIFY_CCCD] || read->handle == s_handles[EXTRA_CCCD]) {
        const uint8_t *cccd = read->handle == s_handles[NOTIFY_CCCD] ? s_notify_cccd : s_extra_cccd;
        memcpy(response.attr_value.value, cccd, 2);
        response.attr_value.len = 2;
    }
    if (read->need_rsp)
        (void)ble_ok("read_response", bk_ble_gatts_send_response(s_interface, read->conn_id, read->trans_id, status, &response));
}

static int32_t gatts_event(bk_gatts_cb_event_t event, bk_gatt_if_t interface, bk_ble_gatts_cb_param_t *param)
{
    (void)interface;
    switch (event) {
    case BK_GATTS_REG_EVT:
        if (param->reg.app_id == APP_ID && ble_ok("register_complete", param->reg.status)) {
            s_interface = param->reg.gatt_if;
            BK_LOGE("SINGLE_BLE", "GATTS_REGISTERED iface=%u\r\n", s_interface);
            (void)ble_ok("create_ff00", bk_ble_gatts_create_attr_tab(s_attributes, s_interface, ATTR_COUNT, 30));
        }
        break;
    case BK_GATTS_CREAT_ATTR_TAB_EVT:
        if (ble_ok("create_ff00_complete", param->add_attr_tab.status) &&
            param->add_attr_tab.handles && param->add_attr_tab.num_handle == ATTR_COUNT) {
            memcpy(s_handles, param->add_attr_tab.handles, sizeof(s_handles));
            (void)ble_ok("start_ff00", bk_ble_gatts_start_service(s_handles[SERVICE]));
        } else {
            BK_LOGE("SINGLE_BLE", "invalid_attribute_table handles=%u\r\n", param->add_attr_tab.num_handle);
        }
        break;
    case BK_GATTS_START_EVT:
        if (param->start.service_handle == s_handles[SERVICE] && ble_ok("start_ff00_complete", param->start.status)) {
            BK_LOGE("SINGLE_BLE", "GATT_READY FF00 notify=%u write=%u\r\n", s_handles[NOTIFY], s_handles[WRITE]);
            configure_advertising();
        }
        break;
    case BK_GATTS_CONNECT_EVT:
        s_conn_id = param->connect.conn_id;
        s_connected = true;
        s_notify_mtu = 23;
        memset(s_notify_cccd, 0, sizeof(s_notify_cccd));
        memset(s_extra_cccd, 0, sizeof(s_extra_cccd));
        BK_LOGE("SINGLE_BLE", "CONNECTED conn=%u\r\n", s_conn_id);
        break;
    case BK_GATTS_DISCONNECT_EVT:
        if (s_connected && param->disconnect.conn_id == s_conn_id) {
            s_connected = false;
            BK_LOGE("SINGLE_BLE", "DISCONNECTED conn=%u\r\n", s_conn_id);
            start_advertising();
        }
        break;
    case BK_GATTS_MTU_EVT:
        if (s_connected && param->mtu.conn_id == s_conn_id && param->mtu.mtu >= 23) {
            const bool can_report = s_notify_mtu < STATUS_FRAME_MTU && param->mtu.mtu >= STATUS_FRAME_MTU;
            s_notify_mtu = param->mtu.mtu;
            BK_LOGE("SINGLE_BLE", "MTU=%u\r\n", s_notify_mtu);
            if (can_report) report_status(2, 1);
        }
        break;
    case BK_GATTS_READ_EVT:
        if (s_connected && param->read.conn_id == s_conn_id) handle_read(&param->read);
        break;
    case BK_GATTS_WRITE_EVT:
        if (s_connected && param->write.conn_id == s_conn_id) handle_write(&param->write);
        break;
    default:
        break;
    }
    return 0;
}

void dn20_ble_start(void)
{
    if (!ble_ok("mac", bk_get_mac(s_mac, MAC_TYPE_BLUETOOTH))) return;
    snprintf(s_name, sizeof(s_name), "DN20_%02x%02x%02x", s_mac[3], s_mac[4], s_mac[5]);
    const uint8_t prefix[] = {
        2, BK_BLE_AD_TYPE_FLAG, 6, 3, BK_BLE_AD_TYPE_16SRV_CMPL, 0, 0xFF,
        sizeof(s_name), BK_BLE_AD_TYPE_NAME_CMPL,
    };
    memcpy(s_adv, prefix, sizeof(prefix));
    memcpy(s_adv + sizeof(prefix), s_name, sizeof(s_name) - 1);
    s_adv_len = sizeof(prefix) + sizeof(s_name) - 1;

    BK_LOGE("SINGLE_BLE", "START name=%s mode=connection_test\r\n", s_name);
    if (!ble_ok("gap_callback", bk_ble_gap_register_callback(gap_event))) return;
    if (!ble_ok("gatts_callback", bk_ble_gatts_register_callback(gatts_event))) return;
    if (ble_ok("register", bk_ble_gatts_app_register(APP_ID)))
        BK_LOGE("SINGLE_BLE", "GATTS_REGISTER_QUEUED\r\n");
}
