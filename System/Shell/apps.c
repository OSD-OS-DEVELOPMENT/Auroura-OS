/* Aurora OS - app registry (order must match the APP_* enum) */
#include "aurora.h"

extern const App app_files, app_notes, app_term, app_settings, app_lumi, app_store, app_calc, app_paint,
                 app_monitor, app_snake, app_clock, app_calendar, app_2048, app_tasks;

const App *const APPS[APP_COUNT] = {
    &app_files, &app_notes, &app_term, &app_settings, &app_lumi, &app_store,
    &app_calc, &app_paint, &app_monitor, &app_snake, &app_clock, &app_calendar, &app_2048, &app_tasks
};
