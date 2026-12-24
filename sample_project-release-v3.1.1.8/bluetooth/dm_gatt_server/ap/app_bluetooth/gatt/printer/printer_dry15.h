/* Diagnostic only. No paper operations, line upload, head ON or SYNC. */
static unsigned dry15_next;
static int dry15_reference(void){
    int rc=tph_mcu_set_head_power(0);
    if(!rc)rc=printer_waste_seek(PRINTER_OC3_PREP_SEARCH_STEPS);
    s_waste_station_ready=0U;
    if(!rc)rc=printer_waste_park_for_preparation();
    if(rc)printer_bidirectional_abort();
    else dry15_next=1;
    os_printf("[DRY15_REF] code=%d head_OFF feed=0 no_prespray\r\n",rc);
    return rc;
}
static int dry15_run(void){
    unsigned trial=dry15_next;
    if(!trial || trial>2 || !printer_link_is_ready() || !s_bidi_known ||
       !s_bidi_at_wiper || s_bidi_right || !s_bidi_full_stroke || s_buf_active)return -7;
    dry15_next=0; /* no automatic retries after an error */
    const unsigned step=trial==1?53U:120U;
    os_printf("[DRY15_BEGIN] trial=%u step_us=%u head_OFF feed=0\r\n",trial,step);
    int rc=tph_mcu_set_head_power(0);
    if(!rc)rc=printer_buffered_leave_wiper();
    for(unsigned leg=0;!rc && leg<2;leg++){
        if(printer_panel_shutting_down()){rc=-20;break;}
        rc=printer_execute_buffered_scan(NULL,leg==0,step,true);
        if(!rc && (s_buf_steps!=printer_buffered_print_span() || s_buf_sync || s_buf_ink))rc=-14;
    }
    if(!rc)rc=printer_bidirectional_finish();
    if(rc)printer_bidirectional_abort();
    else if(trial==1)dry15_next=2;
    os_printf("[DRY15_DONE] trial=%u code=%d next=%u motion_unverified\r\n",trial,rc,dry15_next);
    return rc;
}
