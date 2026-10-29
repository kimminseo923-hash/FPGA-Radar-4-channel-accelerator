#ifndef __UDP_PERF_SERVER_H_
#define __UDP_PERF_SERVER_H_

#ifdef __cplusplus
extern "C" {
#endif


#define UDP_CONN_PORT    5001U


/*
 * UDP/lwIP 초기화
 *
 * return:
 *   0  success
 *  -1  error
 */
int start_application(void);


/*
 * CPU1 S2MM result ring -> PC UDP TX
 */
void ServiceResultTx(void);


#ifdef __cplusplus
}
#endif

#endif
