#include "udp_perf_server.h"
#include "ipc_shared.h"
#include "gic_raw.h"

#include "xil_types.h"
#include "xil_printf.h"

#include "lwip/udp.h"
#include "lwip/pbuf.h"
#include "lwip/inet.h"

#define PC_IP_ADDRESS    "192.168.1.20"
#define PC_UDP_PORT      5002U

/* PC -> CPU0 -> CPU1 MM2S: 2048 slots of 1024 bytes. */
static u32 (* const udp_buf)[UDP_RX_WORDS] =
    (u32 (*)[UDP_RX_WORDS])(UINTPTR)UDP_BASE_BUF;

/* CPU1 processed S2MM -> CPU0: 128 slots of 5120 bytes. */
static u32 (* const result_buf)[RESULT_WORDS] =
    (u32 (*)[RESULT_WORDS])(UINTPTR)DMA_BASE_BUF;

/* Variable UDP response: header + valid objects, at most 1024 bytes. */
static u32 result_udp_packet[RESULT_UDP_WORDS];

volatile u32 dbg_udp_callback = 0U;
volatile u32 dbg_drop_busy = 0U;
volatile u32 dbg_bad_len = 0U;
volatile u32 dbg_copy_fail = 0U;
volatile u32 dbg_udp_tx_try = 0U;
volatile u32 dbg_udp_tx_ok = 0U;
volatile u32 dbg_udp_tx_fail = 0U;
volatile u32 dbg_result_udp_sent = 0U;
volatile u32 dbg_sgi5_send = 0U;
volatile u32 dbg_result_truncated = 0U;
volatile u32 dbg_bad_result_header = 0U;
volatile u32 dbg_bad_result_value = 0U;

static struct udp_pcb *pcb = NULL;
static ip_addr_t pc_ip;



#define FRAME_RX_PACKETS 512U

static int udp_send_result(UINTPTR src_addr, u16_t length)
{
    struct pbuf *tx_pbuf = pbuf_alloc(PBUF_TRANSPORT, length, PBUF_RAM);
    err_t err;

    if (tx_pbuf == NULL)
        return -1;

    err = pbuf_take(tx_pbuf, (const void *)src_addr, length);
    if (err != ERR_OK)
    {
        pbuf_free(tx_pbuf);
        return -1;
    }

    err = udp_sendto(pcb, tx_pbuf, &pc_ip, PC_UDP_PORT);
    pbuf_free(tx_pbuf);

    return (err == ERR_OK) ? 0 : -1;
}

void ServiceResultTx(void)
{
    u32 count = 0U;

    while (count < RESULT_TX_BUDGET)
    {
        u32 cons = ipc->dma_cons;
        u32 prod = ipc->dma_prod;
        u32 idx;
        u32 control;
        u32 records;
        u32 send_records;
        int status;

        if (cons == prod)
            break;

        IpcBarrier();
        idx = cons & RESULT_MASK;
        control = result_buf[idx][0];
        records = control & 0xFFFFU;

        /* CPU1 output contract: [frame:8][0xFF:8][record-count:16]. */
        if ((((control >> 16) & 0xFFU) != 0xFFU) || records > 256U)
        {
            dbg_bad_result_header++;
            dbg_bad_result_value = control;
            /* Keep the slot for inspection; do not silently send garbage. */
            break;
        }

        send_records = records;
        if (send_records > RESULT_MAX_OBJECTS)
            send_records = RESULT_MAX_OBJECTS;

        /* The transmitted count must match the number of transmitted objects. */
        result_udp_packet[0] =
            (control & 0xFFFF0000U) | (send_records & 0xFFFFU);
            
        for (u32 i = 0U; i < send_records; ++i)
            result_udp_packet[i + 1U] = result_buf[idx][i + 1U];

        /* Transmit only the meaningful words, NOT fixed 1024B. */
        u16_t tx_bytes = (u16_t)((send_records + 1U) * sizeof(u32));

        dbg_udp_tx_try++;
        status = udp_send_result(
            (UINTPTR)&result_udp_packet[0],
            tx_bytes);

        if (status != 0)
        {
            dbg_udp_tx_fail++;
            /* Leave dma_cons unchanged; retry this slot next time. */
            break;
        }

        if (records > RESULT_MAX_OBJECTS)
            dbg_result_truncated++;

        dbg_udp_tx_ok++;
        dbg_result_udp_sent++;

        /* UDP PBUF_RAM has already copied all bytes, so release the slot. */
        IpcBarrier();
        ipc->dma_cons = cons + 1U;
        count++;
    }

    
}

volatile u32 want_cnt = 512U; // 2줄씩 512번 

static void udp_recv_callback(void *arg, struct udp_pcb *tpcb, struct pbuf *p, const ip_addr_t *addr, u16_t port)
{
    u32 prod;
    u32 cons;
    u32 idx;
    UINTPTR dst;
    u16_t copied;

    (void)arg;
    (void)tpcb;
    (void)addr;
    (void)port;

    if (p == NULL)
        return;

    dbg_udp_callback++;
    if (p->tot_len != UDP_RX_BYTES)
    {
        dbg_bad_len++;
        pbuf_free(p);
        return;
    }

    prod = ipc->udp_prod;
    cons = ipc->udp_cons;

    if ((u32)(prod - cons) >= UDP_RX_SLOTS)
    {
        dbg_drop_busy++;
        pbuf_free(p);
        return;
    }

    IpcBarrier();
    idx = prod & UDP_RX_MASK;
    dst = (UINTPTR)&udp_buf[idx][0];

    copied = pbuf_copy_partial(p, (void *)dst, UDP_RX_BYTES, 0U);
    pbuf_free(p);

    if (copied != UDP_RX_BYTES)
    {
        dbg_copy_fail++;
        return;
    }
    /*
 * UDP payload 복사가 끝난 후
 * 생산 인덱스를 공개한다.
 */
    IpcBarrier();

    
    /*
     * UDP payload 1024B 저장 완료.
     */
    IpcBarrier();

    u32 next_prod = prod + 1U;

    ipc->udp_prod = next_prod;

    DATA_SYNC;

    /*
     * 512 UDP packets = 1 frame.
     *
     * 512번째 패킷까지 DDR 저장이 완료된
     * 이후 CPU1에 SGI5 송신.
     *
     * 512, 1024, 1536 ... 에서 발생.
     */
    if ((next_prod % FRAME_RX_PACKETS) == 0U)
    {
        IpcBarrier();

        dbg_sgi5_send++;

        GicRaw_SendSgi(CPU1_MASK, SGI_ID_5);
    }

}

int start_application(void)
{
    err_t err;
    
    if (!inet_aton(PC_IP_ADDRESS, &pc_ip))
    {
        xil_printf("Invalid PC IP\r\n");
        return -1;
    }

    pcb = udp_new();
    if (pcb == NULL)
    {
        xil_printf("ERROR: udp_new failed\r\n");
        return -1;
    }

    err = udp_bind(pcb, IP_ADDR_ANY, UDP_CONN_PORT);
    if (err != ERR_OK)
    {
        xil_printf("ERROR: udp_bind = %d\r\n", err);
        udp_remove(pcb);
        pcb = NULL;
        return -1;
    }

    udp_recv(pcb, udp_recv_callback, NULL);
    xil_printf("UDP server port = %u\r\n", UDP_CONN_PORT);
    return 0;
}
