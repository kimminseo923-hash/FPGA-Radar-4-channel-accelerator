#ifndef DMA_RAW_H
#define DMA_RAW_H

#include "xil_types.h"
#include "xparameters.h"
#include "gic_raw.h"

#define DMA_BASE_ADDR     XPAR_XAXIDMA_0_BASEADDR

#define MM2S_DMACR        (DMA_BASE_ADDR + 0x00U)
#define MM2S_DMASR        (DMA_BASE_ADDR + 0x04U)
#define MM2S_SA           (DMA_BASE_ADDR + 0x18U)
#define MM2S_LENGTH       (DMA_BASE_ADDR + 0x28U)

#define S2MM_DMACR        (DMA_BASE_ADDR + 0x30U)
#define S2MM_DMASR        (DMA_BASE_ADDR + 0x34U)
#define S2MM_DA           (DMA_BASE_ADDR + 0x48U)
#define S2MM_LENGTH       (DMA_BASE_ADDR + 0x58U)

#define DMA_RS            (1U << 0)
#define DMA_IOC_IRQ       (1U << 12)
#define DMA_ERR_IRQ       (1U << 14)

#define DMA_SR_IRQ_MASK   (DMA_IOC_IRQ | DMA_ERR_IRQ)

void DmaCpu0mm2sInit(void);

#endif
