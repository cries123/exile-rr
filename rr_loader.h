#ifndef RR_LOADER_H
#define RR_LOADER_H

#ifdef __cplusplus
extern "C" {
#endif

int rr_load_driver(void);
int rr_run_setup(char* result_msg, int max);
int rr_wait_for_game(const char* exe_name, int timeout_ms);

#ifdef __cplusplus
}
#endif

#endif
