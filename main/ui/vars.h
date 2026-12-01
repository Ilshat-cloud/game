#ifndef EEZ_LVGL_UI_VARS_H
#define EEZ_LVGL_UI_VARS_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// enum declarations

// Flow global variables

enum FlowGlobalVariables {
    FLOW_GLOBAL_VARIABLE_LEGEND_OF_GAME = 0,
    FLOW_GLOBAL_VARIABLE_METRICS = 1,
    FLOW_GLOBAL_VARIABLE_POINTS_TEXT = 2,
    FLOW_GLOBAL_VARIABLE_STATUS_TEXT = 3,
    FLOW_GLOBAL_VARIABLE_LEVEL_TITLE = 4,
    FLOW_GLOBAL_VARIABLE_ROUND_INFO = 5,
    FLOW_GLOBAL_VARIABLE_RESULT_TITLE = 6,
    FLOW_GLOBAL_VARIABLE_RESULT_STARS = 7,
    FLOW_GLOBAL_VARIABLE_RESULT_SCORE = 8,
    FLOW_GLOBAL_VARIABLE_RESULT_NOTE = 9
};

// Native global variables

extern const char *get_var_legend_of_game();
extern void set_var_legend_of_game(const char *value);
extern const char *get_var_metrics();
extern void set_var_metrics(const char *value);
extern const char *get_var_points_text();
extern void set_var_points_text(const char *value);
extern const char *get_var_status_text();
extern void set_var_status_text(const char *value);
extern const char *get_var_level_title();
extern void set_var_level_title(const char *value);
extern const char *get_var_round_info();
extern void set_var_round_info(const char *value);
extern const char *get_var_result_title();
extern void set_var_result_title(const char *value);
extern const char *get_var_result_stars();
extern void set_var_result_stars(const char *value);
extern const char *get_var_result_score();
extern void set_var_result_score(const char *value);
extern const char *get_var_result_note();
extern void set_var_result_note(const char *value);

#ifdef __cplusplus
}
#endif

#endif /*EEZ_LVGL_UI_VARS_H*/