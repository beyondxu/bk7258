/* Diagnostic only. No paper operations, line upload, head ON or SYNC. */
/* PL_START_PERIOD_US is also the slowest supported cruise: the ramp
 * subtracts cruise from start using unsigned arithmetic. */
static const unsigned dry17_us[]={53U,60U,68U,72U,73U};
enum { DRY17_TRIALS=sizeof(dry17_us)/sizeof(dry17_us[0]) };
static unsigned dry17_next;
static int dry17_reference(void){
    dry17_next=0;
    int rc=tph_mcu_set_head_power(0);
    if(!rc)rc=printer_waste_seek(PRINTER_OC3_PREP_SEARCH_STEPS);
    s_waste_station_ready=0U;
    if(!rc)rc=printer_waste_park_for_preparation();
    if(rc)printer_bidirectional_abort();
    else dry17_next=1;
    os_printf("[DRY17_REF] code=%d head_OFF feed=0 no_prespray\r\n",rc);
    return rc;
}
static int dry17_run(void){
    unsigned trial=dry17_next;
    if(!trial || trial>DRY17_TRIALS || !printer_link_is_ready() || !s_bidi_known ||
       !s_bidi_at_wiper || s_bidi_right || !s_bidi_full_stroke || s_buf_active)return -7;
    dry17_next=0; /* no automatic retries after an error */
    const unsigned step=dry17_us[trial-1U];
    /* Leave 0.5 s of the existing 5 s watchdog budget for overhead. */
    if(step<53U || step>PL_START_PERIOD_US || printer_buffered_print_span()>4500000U/PL_START_PERIOD_US){
        os_printf("[DRY17_BLOCKED] timing_or_travel_limit\r\n");
        return -14;
    }
    os_printf("[DRY17_BEGIN] trial=%u step_us=%u step_hz=%u head_OFF feed=0\r\n",trial,step,1000000U/step);
    int rc=tph_mcu_set_head_power(0);
    if(!rc)rc=printer_buffered_leave_wiper();
    for(unsigned leg=0;!rc && leg<2;leg++){
        if(printer_panel_shutting_down()){rc=-20;break;}
        rc=printer_execute_buffered_scan(NULL,leg==0,step,true);
        if(!rc && (s_buf_steps!=printer_buffered_print_span() || s_buf_sync || s_buf_ink))rc=-14;
    }
    if(!rc)rc=printer_bidirectional_finish();
    if(rc)printer_bidirectional_abort();
    else if(trial<DRY17_TRIALS)dry17_next=trial+1U;
    os_printf("[DRY17_DONE] trial=%u code=%d next=%u motion_unverified\r\n",trial,rc,dry17_next);
    return rc;
}
