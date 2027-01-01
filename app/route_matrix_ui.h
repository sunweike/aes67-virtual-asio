#ifndef ROUTE_MATRIX_UI_H
#define ROUTE_MATRIX_UI_H

#include <windows.h>
#include "../core/aes67_config.h"
#include "../core/aes67_engine.h"

void route_ui_init(HINSTANCE hInst, int dpi, HWND mainHwnd,
                   Aes67Engine *engine, const Aes67Config *cfg_ptr, HICON icon);
void route_ui_shutdown(void);

/* Open (or bring to front) the built-in zero-grey Dark Studio Routing Matrix window */
void route_ui_show_window(HWND parent);
HWND route_ui_get_hwnd(void);

/* Trigger non-blocking background ARC decoder query to sync speaker labels & lock state */
void route_ui_trigger_bg_sync(bool force_now);

/* Get short speaker label mapped to 0-based PC ASIO channel (hardware name if set, else empty) */
void route_ui_get_speaker_label(int pc_ch_zero_based, wchar_t *out, int cap);

/* Get active discovered decoder IP (for universal multi-subnet Web UI button, no hardcoded IP) */
void route_ui_get_active_decoder_ip(char *out, int cap);

/* Get concise decoder routing summary for main window telemetry card */
void route_ui_get_summary(wchar_t *out, int cap, int *out_aes67_locked, int *out_rx_total);

/* Headless/CLI helper to auto-bind routing (mode: 0=inherit, 1=restore, 2=semantic SMPTE/MPV) or set hw latency */
int  route_ui_cli_action(Aes67Engine *engine, const Aes67Config *cfg,
                         int route_mode, int set_hw_lat_us,
                         char *report_out, int report_cap);

#endif /* ROUTE_MATRIX_UI_H */
