#include <stdio.h>

#include "xil_cache.h"
#include "xparameters.h"
#include "xil_printf.h"

#include "dma_raw.h"

#include "xemacps.h"
#include "xil_types.h"
#include "xil_cache.h"

#include "xil_exception.h"
#include "xil_mmu.h"
#include "xil_io.h"

#include "xinterrupt_wrap.h"
#include "ipc_shared.h"

#include <stdint.h>

#define FFT_N       16
#define ANT_COUNT    4

typedef struct {
    float re;
    float im;
} complex_t;

/* W16[k] = exp(-j * 2*pi*k/16) */
static const complex_t W16[8] = {
    { 1.0000000f,  0.0000000f },
    { 0.9238795f, -0.3826834f },
    { 0.7071068f, -0.7071068f },
    { 0.3826834f, -0.9238795f },
    { 0.0000000f, -1.0000000f },
    {-0.3826834f, -0.9238795f },
    {-0.7071068f, -0.7071068f },
    {-0.9238795f, -0.3826834f }
};

volatile u32 dma_tx_end = 0;
volatile u32 dma_rx_end = 0;
volatile u32 dma_error  = 0U;

volatile u32 dma_tx_status = 0U;
volatile u32 dma_rx_status = 0U;

volatile u32 dbg_mm2s_irq  = 0U;
volatile u32 dbg_mm2s_ioc  = 0U;
volatile u32 dbg_mm2s_err  = 0U;
volatile u32 dbg_sgi6_recv = 0U;
volatile u32 dbg_sgi5_send = 0U;

volatile u32 dbg_sgi5_recv = 0U;
volatile u32 dbg_sgi6_send = 0U;

static volatile u32 mm2s_busy = 0U;
static volatile u32 s2mm_busy = 0U;

extern volatile u32 dbg_udp_tx_try;
extern volatile u32 dbg_udp_tx_ok;
extern volatile u32 dbg_udp_tx_fail;

volatile u32 sgi5_pending;
volatile ipc_ctrl_t * const ipc = (volatile ipc_ctrl_t *)(UINTPTR)IPC_CTRL_ADDR;
static u32 (* const udp_buf)[UDP_RX_WORDS] = (u32 (*)[UDP_RX_WORDS])(UINTPTR)UDP_BASE_BUF;
static u32 (* const result_buf)[RESULT_WORDS] = (u32 (*)[RESULT_WORDS])(UINTPTR)DMA_BASE_BUF;
static u32 result_rd_idx = 0U;


#define EMPTY_MARKER  0x80000000U
#define RECORD_BYTES  20U
#define RECORD_WORDS  5U

static volatile u32 s2mm_done = 0U;
static volatile u32 s2mm_done_bytes = 0U;

static u32 s2mm_active_idx = 0U;

volatile u32 dbg_empty_count = 0U;
volatile u32 dbg_result_count = 0U;

// 임시 추가!

volatile u32 complete_one_frame = 0U;
volatile u32 mm2s_active_cons = 0U;


#define FRAME_RX_PACKETS       512U
#define DMA_BLOCK_PACKETS      128U
#define DMA_BLOCK_BYTES \
    (UDP_RX_BYTES * DMA_BLOCK_PACKETS)

#define DMA_BLOCKS_PER_FRAME \
    (FRAME_RX_PACKETS / DMA_BLOCK_PACKETS)

/*
 * CPU1 SGI5 수신 시 확인한
 * 최종 완료 프레임의 UDP 생산 인덱스.
 */
static volatile u32 sgi5_announced_prod = 0U;

/*
 * MM2S 4회 전송 상태.
 */
static volatile u32 frame_mm2s_active = 0U;
static volatile u32 frame_mm2s_completed = 0U;

volatile u32 dbg_frame_dma_start = 0U;
volatile u32 dbg_frame_dma_done = 0U;

//



static u8 radar_frame_id = 0U;

int AngleFFT16(const complex_t antenna[ANT_COUNT], float *peak_power)
{
    complex_t fft[FFT_N];

    int peak_bin = 0;
    float max_power = 0.0f;

    /* =========================================
     * FOR 1: Zero Padding + Bit Reversal
     * ========================================= */
    for (int i = 0; i < FFT_N; i++)
    {
        int rev = ((i & 1) << 3) | ((i & 2) << 1) | ((i & 4) >> 1) | ((i & 8) >> 3);

        if (i < ANT_COUNT) {
            fft[rev] = antenna[i];
        }
        else {
            fft[rev].re = 0.0f;
            fft[rev].im = 0.0f;
        }
    }

    /* =========================================
     * FOR 2: Radix-2 FFT
     * 4 stages x 8 butterflies = 32 operations
     * ========================================= */
    for (int op = 0; op < 32; op++)
    {
        int stage = op / 8;
        int n     = op % 8;

        int half  = 1 << stage;
        int group = n / half;
        int j     = n % half;

        int a = group * (half * 2) + j;
        int b = a + half;

        int wi = j * (8 / half);

        complex_t u = fft[a];
        complex_t v = fft[b];

        float tr = v.re * W16[wi].re - v.im * W16[wi].im;
        float ti = v.re * W16[wi].im + v.im * W16[wi].re;

        fft[a].re = u.re + tr;
        fft[a].im = u.im + ti;

        fft[b].re = u.re - tr;
        fft[b].im = u.im - ti;
    }

    /* =========================================
     * FOR 3: Magnitude + Maximum Bin
     * ========================================= */
    for (int k = 0; k < FFT_N; k++)
    {
        float power = fft[k].re * fft[k].re + fft[k].im * fft[k].im;

        if (power > max_power)
        {
            max_power = power;
            peak_bin = k;
        }
    }

    if (peak_power != 0)
        *peak_power = max_power;

    /* Signed FFT Bin */
    if (peak_bin >= 8)
        peak_bin -= 16;

    return peak_bin;
}




static void SetupMemoryAttributes(void)
{
    /* IPC control */
    Xil_SetTlbAttributes(
        IPC_CTRL_ADDR,
        NORM_NONCACHE
    );

    /* UDP input buffer: 2 MiB */
    Xil_SetTlbAttributes(
        UDP_BASE_BUF,
        NORM_NONCACHE
    );

    /* DMA result buffer: 128 x 5120 B */
    Xil_SetTlbAttributes(
        DMA_BASE_BUF,
        NORM_NONCACHE
    );

    DATA_SYNC;
}


static void DmaMm2sIrqHandler(void *Ref)
{
    u32 status;

    (void)Ref;

    dma_tx_end++;


    status = REG32(MM2S_DMASR);
    dma_tx_status = status;

    /*
     * W1C IRQ clear
     */
    REG32(MM2S_DMASR) = status & DMA_SR_IRQ_MASK;

    DATA_SYNC;


    if ((status & DMA_ERR_IRQ) != 0U)
    {
        dbg_mm2s_err++;
        dma_error = 1U;

        mm2s_busy = 0U;

        return;
    }


    
    if ((status & DMA_IOC_IRQ) != 0U)
    {
        dbg_mm2s_ioc++;

        /*
         * 완료된 128개 UDP 슬롯 반환.
         */
        DATA_SYNC;

        ipc->udp_cons =
            mm2s_active_cons + DMA_BLOCK_PACKETS;

        IpcBarrier();

        /*
         * 프레임 내부 DMA 완료 횟수.
         */
        frame_mm2s_completed++;

        /*
         * 4회 DMA가 전부 끝나면
         * 1프레임 처리 완료.
         */
        if (frame_mm2s_completed ==
            DMA_BLOCKS_PER_FRAME)
        {
            frame_mm2s_active = 0U;
            frame_mm2s_completed = 0U;

            dbg_frame_dma_done++;
        }

        mm2s_busy = 0U;
    }

}
u32 empty_buf = 0;

static void DmaS2mmIrqHandler(void *Ref)
{
    u32 status;

    (void)Ref;

    status = REG32(S2MM_DMASR);
    dma_rx_status = status;

    REG32(S2MM_DMASR) = status & DMA_SR_IRQ_MASK;
    DATA_SYNC;

    if ((status & DMA_ERR_IRQ) != 0U)
    {
        dma_error = 1U;
        s2mm_busy = 0U;
        return;
    }

    if ((status & DMA_IOC_IRQ) != 0U)
    {
        dma_rx_end++;

        // 전역변수에 실제 수신 길이 저장
        s2mm_done_bytes = REG32(S2MM_LENGTH);

        DATA_SYNC;

        s2mm_done = 1U;

        // 여기서는 dma_prod 증가 금지
        // 여기서는 SGI6 전송 금지
        // 여기서는 s2mm_busy 해제 금지
    }
}



static void Sgi5Handler(void *Ref)
{
    u32 prod;

    (void)Ref;

    IpcBarrier();

    prod = ipc->udp_prod;

    /*
     * 완료된 512-packet 프레임 경계까지만 승인.
     *
     * 예:
     * prod = 512  -> 512
     * prod = 600  -> 512
     * prod = 1024 -> 1024
     */
    sgi5_announced_prod =
        prod - (prod % FRAME_RX_PACKETS);

    dbg_sgi5_recv++;
}


static int SetupCpu1Interrupts(void)
{
    int status;
    u32 mm2s_intr;
    u32 s2mm_intr;
    u32 sgi5_intr;
    UINTPTR intc_parent;

    intc_parent = XGetEncodedIntcBaseAddr(XPAR_XSCUGIC_0_BASEADDR, XINTC_TYPE_IS_SCUGIC);

    status = XGetEncodedIntrId(121U, 4U, XSPI, XINTC_TYPE_IS_SCUGIC, &mm2s_intr);
    if (status != XST_SUCCESS)
    {
        return status;
    }
    status = XGetEncodedIntrId(122U, 4U, XSPI, XINTC_TYPE_IS_SCUGIC, &s2mm_intr);
    if (status != XST_SUCCESS)
    {
        return status;
    }

    status = XSetupInterruptSystem(NULL, (void *)DmaMm2sIrqHandler, mm2s_intr, intc_parent, XINTERRUPT_DEFAULT_PRIORITY);
    if (status != XST_SUCCESS)
    {
        return status;
    }
    status = XSetupInterruptSystem(NULL, (void *)DmaS2mmIrqHandler, s2mm_intr, intc_parent, XINTERRUPT_DEFAULT_PRIORITY);
    if (status != XST_SUCCESS)
    {
        return status;
    }

    status = XGetEncodedIntrId(
    SGI_ID_5, 1U, XSGI,
    XINTC_TYPE_IS_SCUGIC, &sgi5_intr);

    if (status != XST_SUCCESS) {
       return status;
    }

    return XSetupInterruptSystem(NULL, (void *)Sgi5Handler, sgi5_intr, intc_parent, XINTERRUPT_DEFAULT_PRIORITY);
}

static void DmaCpu1Init(void)
{
    dma_error = 0U;

    /*
     * Pending IRQ clear
     */
    REG32(MM2S_DMASR) = DMA_SR_IRQ_MASK;
    REG32(S2MM_DMASR) = DMA_SR_IRQ_MASK;

    /*
     * Both channels RUN
     * + IOC interrupt
     * + Error interrupt
     */
    REG32(MM2S_DMACR) = DMA_RS | DMA_IOC_IRQ | DMA_ERR_IRQ;
    REG32(S2MM_DMACR) = DMA_RS | DMA_IOC_IRQ | DMA_ERR_IRQ;

    DATA_SYNC;
}

void MacConfig_SgmiiPcs(XEmacPs *xemacpsp, u32 phy_addr)
{
    (void)xemacpsp;
    (void)phy_addr;
}



// dma 송신단



static void TryStartMm2s(void)
{
    u32 prod;
    u32 cons;
    u32 idx;
    u32 completed_waiting;
    UINTPTR addr;

    if ((dma_error != 0U) || (mm2s_busy != 0U))
        return;

    IpcBarrier();

    cons = ipc->udp_cons;
    prod = ipc->udp_prod;

    /*
     * 1. 아직 프레임 DMA가 시작되지 않았다면
     *    SGI5로 승인된 완성 프레임이
     *    있는지 확인한다.
     */
    if (frame_mm2s_active == 0U)
    {
        completed_waiting =
            (u32)(sgi5_announced_prod - cons);

        /*
         * SGI5가 승인한 완성 데이터가
         * 512패킷 이상이어야 시작.
         *
         * 링 크기를 벗어난 오래된
         * notification은 거부한다.
         */
        if ((completed_waiting < FRAME_RX_PACKETS) ||
            (completed_waiting > UDP_RX_SLOTS))
        {
            return;
        }

        /*
         * DDR 생산 인덱스도 검증.
         */
        if ((u32)(prod - cons) < FRAME_RX_PACKETS)
            return;

        frame_mm2s_active = 1U;
        frame_mm2s_completed = 0U;

        dbg_frame_dma_start++;
    }

    /*
     * 2. 승인된 프레임 내부에서
     *    128패킷씩 DMA 전송.
     */
    if ((u32)(prod - cons) < DMA_BLOCK_PACKETS)
        return;

    idx = cons & UDP_RX_MASK;

    if (idx > (UDP_RX_SLOTS - DMA_BLOCK_PACKETS))
    {
        dma_error = 1U;
        return;
    }

    addr = (UINTPTR)&udp_buf[idx][0];

    mm2s_active_cons = cons;

    mm2s_busy = 1U;

    REG32(MM2S_SA) = (u32)addr;

    DATA_SYNC;

    REG32(MM2S_LENGTH) = DMA_BLOCK_BYTES;
}




// dma 수신단 

float peak_power;
u32 result_point_buf[256];

static int ProcessResultSlot(u32 idx, u32 bytes, u8 frame_id)
{
    u32 records;

    // 1. 빈 프레임 검사
    if ((bytes == 4U) && (result_buf[idx][0] == EMPTY_MARKER))
    {
        records = 0U;
    }
    else
    {
        // 2. 정상 레코드 길이 검사
        if ((bytes == 0U) || (bytes > RESULT_BYTES) || ((bytes % RECORD_BYTES) != 0U))
        {
            return -1;
        }

        records = bytes / RECORD_BYTES;

        if (records > 256U)
            return -1;
    }

    // 3. 검출 객체별 Angle FFT
    for (u32 i = 0U; i < records; i++)
    {
        u32 base = i * RECORD_WORDS;
        u32 header = result_buf[idx][base];

        complex_t antenna[ANT_COUNT];

        for (u32 ch = 0U; ch < ANT_COUNT; ch++)
        {
            u32 iq = result_buf[idx][base + 1U + ch];

            // IQ 포맷 가정:
            // [15:0]  Real
            // [31:16] Imag
            antenna[ch].re = (float)(int16_t)(iq & 0xFFFFU);

            antenna[ch].im = (float)(int16_t)(iq >> 16);
        }

        float power;
        int peak_bin = AngleFFT16(antenna, &power);

        // Signed FFT bin을 8비트 코드로 저장
        u8 z_code = (u8)(int8_t)peak_bin;

        // [Frame][line_count][sample_count][Angle Bin]
        u32 packed_xyz = ((u32)frame_id << 24) | (header & 0x00FFFF00U) | (u32)z_code;

        // 같은 슬롯 내부에 압축 저장
        result_buf[idx][i + 1U] = packed_xyz;
    }

    // 4. 첫 워드에 프레임 제어 정보 기록
    result_buf[idx][0] = ((u32)frame_id << 24) | 0x00FF0000U | (records & 0xFFFFU);

    DATA_SYNC;

    return (int)records;
}

static void TryStartS2mm(void)
{
    u32 prod;
    u32 cons;
    u32 idx;
    UINTPTR addr;

    if (dma_error != 0U)
        return;

    /*
     * 1. 이전 S2MM 수신 완료 처리
     */
    if (s2mm_done != 0U)
    {
        u32 done_idx = s2mm_active_idx;
        u32 bytes = s2mm_done_bytes;

        DATA_SYNC;

        // 프레임당 한 번 증가
        u8 frame_id = radar_frame_id++;

        int records = ProcessResultSlot(done_idx, bytes, frame_id);

        if (records < 0)
        {
            // 잘못된 DMA 결과 길이
            dma_error = 1U;
        }
        else
        {
            if (records == 0)
            {
                dbg_empty_count++;
            }
            else
            {
                dbg_result_count += (u32)records;
            }

            /*
             * 빈 프레임 포함!
             *
             * ProcessResultSlot()이
             * [0]에 프레임 제어 워드를 저장했고
             * [1...]에 N개 좌표를 저장했음.
             */

            DATA_SYNC;

            ipc->dma_prod++;

            DATA_SYNC;

            // 압축이 끝난 결과만 CPU0에 통지
            GicRaw_SendSgi(CPU0_MASK, SGI_ID_6);
        }

        s2mm_done = 0U;
        s2mm_busy = 0U;
    }

    /*
     * 2. DMA 에러 또는 사용 중 검사
     */
    if ((dma_error != 0U) || (s2mm_busy != 0U))
    {
        return;
    }

    /*
     * 3. 결과 링 버퍼 여유 검사
     */
    prod = ipc->dma_prod;
    cons = ipc->dma_cons;

    if ((u32)(prod - cons) >= RESULT_SLOTS)
    {
        return;
    }

    IpcBarrier();

    /*
     * 4. 다음 S2MM DMA 시작
     */
    idx = prod & RESULT_MASK;
    addr = (UINTPTR)&result_buf[idx][0];

    s2mm_active_idx = idx;
    s2mm_busy = 1U;

    REG32(S2MM_DA) = (u32)addr;
    REG32(S2MM_LENGTH) = RESULT_BYTES;
}


/* ---------------------------------------------------------
 * MAIN
 * --------------------------------------------------------- */
int main(void)
{

    SetupMemoryAttributes();

    if (SetupCpu1Interrupts() != XST_SUCCESS)
    {
        xil_printf("CPU1 interrupt setup failed\r\n");
        return -1;
    }

    DmaCpu1Init();

    DATA_SYNC;

    while (1)
    {
         TryStartS2mm();
         TryStartMm2s();
    }

    return 0;
}
