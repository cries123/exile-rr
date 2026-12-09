#ifndef RR_UPDATE_H
#define RR_UPDATE_H

#ifdef __cplusplus
extern "C" {
#endif

#define EXILE_VERSION "1.0.7"

int  rr_check_update(char* new_version, int max, char* download_url, int url_max);
int  rr_auto_update(void);
void rr_cleanup_old(void);

#ifdef __cplusplus
}
#endif

#endif
