#include <stdio.h>
#include "xil_types.h"
#include "xil_io.h"

/* =========================================================
 * GIC BASE
 * ========================================================= */
#define GICD_BASE              0xF9010000U
#define GICC_BASE              0xF9020000U

#define GICD_CTLR              (GICD_BASE + 0x000U)
#define GICD_IGROUPR0          (GICD_BASE + 0x080U)
#define GICD_ISENABLER0        (GICD_BASE + 0x100U)

#define GICD_IPRIORITY_BASE    (GICD_BASE + 0x400U)
#define GICD_ITARGETSR_BASE    (GICD_BASE + 0x800U)
#define GICD_ICFGR_BASE        (GICD_BASE + 0xC00U)

#define GICD_SGIR              (GICD_BASE + 0xF00U)

/* CPU Interface */
#define GICC_CTLR              (GICC_BASE + 0x000U)
#define GICC_PMR               (GICC_BASE + 0x004U)
#define GICC_BPR               (GICC_BASE + 0x008U)
#define GICC_IAR               (GICC_BASE + 0x00CU)
#define GICC_EOIR              (GICC_BASE + 0x010U)

/* =========================================================
 * MMIO
 * ========================================================= */
#define REG32(addr) (*(volatile u32 *)(UINTPTR)(addr))
#define REG8(addr)  (*(volatile u8  *)(UINTPTR)(addr))

/* =========================================================
 * Interrupt ID
 * ========================================================= */

/* CPU0 <-> CPU1 communication */
#define SGI_ID_5               5U
#define SGI_ID_6               6U

/* AXI DMA IRQ */
#define PL_IRQ0_ID             121U   /* MM2S -> CPU0 */
#define PL_IRQ1_ID             122U   /* S2MM -> CPU1 */

/* CPU target */
#define CPU0_MASK              (1U << 0)
#define CPU1_MASK              (1U << 1)
#define CPU2_MASK              (1U << 2)
/* =========================================================
 * GLOBAL GIC INITIALIZATION
 *
 * CPU0에서 단 한 번만 실행
 *
 * SPI 121 : AXI DMA MM2S -> CPU0
 * SPI 122 : AXI DMA S2MM -> CPU1
 * ========================================================= */

static inline void GicRaw_InitGlobalCpu0(void)
{
    volatile u32 *igroup;
    //volatile u32 *isenabler;
    //volatile u32 *icfgr;

    //u32 reg;
    //u32 cfg_index;
    //u32 shift0;
    //u32 shift1;

    //u32 shift;

    /* -----------------------------------------------------
     * SPI 121 / 122 -> Group0
     * ----------------------------------------------------- */
    igroup = (volatile u32 *)(UINTPTR)GICD_IGROUPR0;

    igroup[PL_IRQ0_ID / 32U] &= ~((1U << (PL_IRQ0_ID % 32U)) | (1U << (PL_IRQ1_ID % 32U)));


    /* -----------------------------------------------------
     * Priority
     *
     * 0x80 priority
     REG8(GICD_IPRIORITY_BASE + PL_IRQ0_ID) = 0x80U;
     REG8(GICD_IPRIORITY_BASE + PL_IRQ1_ID) = 0x80U;

     * ----------------------------------------------------- */
    

    /* -----------------------------------------------------
     * CPU Target
     *
     * DMA MM2S IRQ 121 -> CPU0
     * DMA S2MM IRQ 122 -> CPU1
     REG8(GICD_ITARGETSR_BASE + PL_IRQ0_ID) = CPU0_MASK;
     REG8(GICD_ITARGETSR_BASE + PL_IRQ1_ID) = CPU1_MASK;
     * ----------------------------------------------------- */
    


    /* -----------------------------------------------------
     * Trigger configuration
     *
     * SPI:
     * 10b = edge-triggered
     *
     * IRQ121, IRQ122는 같은 ICFGR word에 존재
     icfgr = (volatile u32 *)(UINTPTR)GICD_ICFGR_BASE;

    cfg_index = PL_IRQ0_ID / 16U;

    shift0 = (PL_IRQ0_ID % 16U) * 2U;
    shift1 = (PL_IRQ1_ID % 16U) * 2U;

    reg = icfgr[cfg_index];
    reg &= ~((3U << shift0) | (3U << shift1));

    icfgr[cfg_index] = reg;

     * ----------------------------------------------------- */


    // 얘는 id 등록을 여기서 안하고 cpu1에서 최상위 인터럽트만 등록할거니까
    // REG8(GICD_IPRIORITY_BASE + 122) = 0x80U;


    // 추가 - cpu1에서 122번 인터럽트를 어떻게 받을지 트리거 방식을 정하려고함 121이랑 6번은 main에서 함
    

    /*
    icfgr = (volatile u32 *)(UINTPTR)GICD_ICFGR_BASE;

    cfg_index = PL_IRQ1_ID / 16U;        // 122 / 16 = 7 
    shift     = (PL_IRQ1_ID % 16U) * 2U; // 10 * 2 = 20 

    reg = icfgr[cfg_index];
    reg &= ~(2U << shift);

    icfgr[cfg_index] = reg;
    */

    

    /* -----------------------------------------------------
     * Enable SPI 121 / 122 (121번은 main문에서 할거 122만 남기자) 
    isenabler[PL_IRQ0_ID / 32U] = (1U << (PL_IRQ0_ID % 32U)) | (1U << (PL_IRQ1_ID % 32U));
    isenabler = (volatile u32 *)(UINTPTR)GICD_ISENABLER0;

    isenabler[PL_IRQ0_ID / 32U] = (1U << (PL_IRQ1_ID % 32U));
     * ----------------------------------------------------- */
    


    /* -----------------------------------------------------
     * Enable Distributor Group0
     * ----------------------------------------------------- */
    REG32(GICD_CTLR) |= 0x1U;

    DATA_SYNC;
}

/* =========================================================
 * LOCAL CPU INITIALIZATION
 *
 * CPU0 실행
 * CPU1 실행
 *
 * 각 CPU가 자기 banked register / CPU interface를 설정
 * ========================================================= */
static inline void GicRaw_InitLocalCpu(void)
{
    /* -----------------------------------------------------
     * SGI5 / SGI6 -> Group0
     *
     * SGI 영역은 CPU별 banked
     * CPU0, CPU1 각각 실행해야 함
     * ----------------------------------------------------- */
    DATA_SYNC;

    REG32(GICD_IGROUPR0) &= ~((1U << SGI_ID_5) | (1U << SGI_ID_6));


    /* -----------------------------------------------------
     * SGI Priority
     *
     * 이것도 CPU별 banked
    REG8(GICD_IPRIORITY_BASE + SGI_ID_5) = 0x80U;
    REG8(GICD_IPRIORITY_BASE + SGI_ID_6) = 0x80U;
     * ----------------------------------------------------- */
    


    /* -----------------------------------------------------
     * CPU Interface Priority Mask
     *
     * priority 0x80을 받기 위해 PMR = 0xF0
     * ----------------------------------------------------- */
    REG32(GICC_PMR) = 0xF0U;


    /* -----------------------------------------------------
     * CPU Interface Group0 Enable
     * ----------------------------------------------------- */
    REG32(GICC_CTLR) |= 0x1U;

    DATA_SYNC;
}



static inline void GicRaw_SendSgi(u32 CpuMask,u32 int_id)
{
    REG32(GICD_SGIR) = (CpuMask << 16) | int_id;

    DATA_SYNC;
}
