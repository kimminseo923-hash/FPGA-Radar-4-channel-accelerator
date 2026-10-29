#ifndef IPC_SHARED_H
#define IPC_SHARED_H

#include "xil_types.h"

/* CPU0 and CPU1 MUST compile against identical IPC_SHARED_H constants. */
#define IPC_CTRL_ADDR        0x16E00000UL
#define BLOCK_SIZE_2MB       0x00200000UL
#define UDP_BASE_BUF         0x17000000UL
#define DMA_BASE_BUF         0x18000000UL

/* PC -> CPU0 -> CPU1 -> MM2S: 1024 bytes per UDP/DMA transaction. */
#define UDP_RX_BYTES         1024U
#define UDP_RX_WORDS         (UDP_RX_BYTES / sizeof(u32))
#define UDP_RX_SLOTS         2048U
#define UDP_RX_MASK          (UDP_RX_SLOTS - 1U)

/* PL -> CPU1 S2MM: up to 256 target records x 5 uint32 per record. */
#define RESULT_BYTES         5120U
#define RESULT_WORDS         (RESULT_BYTES / sizeof(u32))
#define RESULT_SLOTS         128U
#define RESULT_MASK          (RESULT_SLOTS - 1U)

/* CPU0 -> PC: variable packet: 1 uint32 header + 0..255 uint32 targets. */
#define RESULT_UDP_WORDS     256U
#define RESULT_UDP_BYTES     (RESULT_UDP_WORDS * sizeof(u32))  /* maximum */
#define RESULT_MAX_OBJECTS   (RESULT_UDP_WORDS - 1U)
#define RESULT_TX_BUDGET     8U

typedef struct
{
    volatile u32 udp_prod;  /* CPU0 writes */
    volatile u32 udp_cons;  /* CPU1 writes */
    volatile u32 dma_prod;  /* CPU1 writes */
    volatile u32 dma_cons;  /* CPU0 writes */
} __attribute__((aligned(64))) ipc_ctrl_t;

extern volatile ipc_ctrl_t * const ipc;

static inline void IpcBarrier(void)
{
    __asm__ __volatile__("dsb sy" ::: "memory");
}

/* C compile-time guards: DDR regions are each 2MiB. */
typedef char ipc_udp_packet_size_check[(UDP_RX_WORDS * sizeof(u32) == 1024U) ? 1 : -1];
typedef char ipc_s2mm_packet_size_check[(RESULT_WORDS * sizeof(u32) == 5120U) ? 1 : -1];
typedef char ipc_udp_ring_size_check[(UDP_RX_BYTES * UDP_RX_SLOTS <= BLOCK_SIZE_2MB) ? 1 : -1];
typedef char ipc_result_ring_size_check[(RESULT_BYTES * RESULT_SLOTS <= BLOCK_SIZE_2MB) ? 1 : -1];
typedef char ipc_udp_output_limit_check[(RESULT_UDP_BYTES == 1024U) ? 1 : -1];

#endif /* IPC_SHARED_H */
