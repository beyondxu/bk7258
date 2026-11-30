#ifndef PRINTER_PANEL_H
#define PRINTER_PANEL_H

#include <stdbool.h>

void printer_panel_init(void);
void printer_panel_beep(void);
void printer_panel_buzzer(bool on);
void printer_panel_shutdown(void);
void printer_panel_shutdown_beep(void);
bool printer_panel_shutting_down(void);
bool printer_panel_paper_ready(void);
bool printer_panel_paper_present(void);

#endif
