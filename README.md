# 4-Channel FMCW Radar Accelerator on ZCU104

A four-channel FPGA accelerator for FMCW radar processing. The ZCU104 runs parallel range–Doppler FFTs and CA-CFAR detection, then stores selected detections in memory. CPU 1 estimates angles from these detections and sends the results to CPU 0 for transmission to the PC.

ZCU104에서 **4채널 레이더 한 프레임을 DMA 전송 포함 1.7 ms**에 처리했습니다. 네 채널의 검출 좌표를 입력 단계에서 비교하도록 RTL을 변경해 **Target RAM 블록의 BRAM 사용량을 21개에서 13개로** 줄였습니다.

## 성능과 검증 범위

| 측정 항목 | 결과 | 실험 조건 |
| --- | ---: | --- |
| FPGA 처리 시간 | **1.7 ms/프레임** | 128 × 256 × 4 입력, 타깃 1개, DMA 포함 |
| MATLAB 처리 시간 | 9.7931 ms/프레임 | 동일 입력 크기 및 타깃 조건, Intel Core i7 12세대 단일 코어 |
| FPGA 처리량 | 400 FPS 이상 | PL 가속기 기준 |
| 시스템 입력 테스트 | 60 FPS에서 프레임 유실 없음 | PC에서 저장 데이터를 UDP로 재생, PS 포함 |

위 단일 타깃 테스트에서 MATLAB과 FPGA의 처리 시간 비율은 약 **5.76배**입니다. 60 FPS는 PC에서 데이터를 전송해 유실 여부를 확인한 속도입니다. 전체 시스템의 최대 처리량은 별도로 측정하지 않았습니다.

기능 검증에는 MATLAB에서 생성한 모의 신호를 사용했습니다. 입력에 지정한 거리·속도·각도와 처리 결과를 비교했고, 별도로 저장 데이터를 재생하여 프레임 유실 여부를 확인했습니다.

## CFAR CA , Target Ram 내부 아키텍쳐
<img width="1480" height="514" alt="ca-cfar-architecture" src="https://github.com/user-attachments/assets/8e5f63f3-4125-4753-94d8-9f47e65eb09d" />
<img width="1597" height="637" alt="target-ram-architecture" src="https://github.com/user-attachments/assets/081844a5-39b5-463e-9050-a32b2513996c" />


## 데이터 흐름

```mermaid
flowchart TD
    PC["PC · MATLAB 데이터 재생"] -->|UDP| RX["CPU 0 · 수신"]
    RX --> DMA["AXI DMA"]
    subgraph PL["PL · 100 MHz"]
        MUX["채널 분배 MUX"] --> R["128-point Range FFT × 4"]
        R --> T["전치 버퍼"]
        T --> D["256-point Doppler FFT × 4"]
        D --> C["CA-CFAR × 4"]
        C --> S["Target RAM · 채널별 검출 좌표 비교 및 선택"]
    end
    DMA --> MUX
    S -->|추출 결과| MEM["DDR4 메모리"]
    MEM --> CPU1["CPU 1"]
    CPU1 --> ANG["Angle FFT 처리"]
    ANG --> TX["CPU 0 · 송신"]
    TX -->|UDP| VIEW["PC · 결과 시각화"]
```

## 설계에서 해결한 문제

### 검출 좌표를 저장하는 시점 변경

초기 구조는 네 채널의 검출 좌표를 핑퐁 버퍼에 먼저 저장한 뒤 채널 간 공통 좌표를 찾았습니다. 이때 비교 과정에서 버릴 좌표도 메모리를 차지했습니다.

개선한 구조는 AXI-Stream의 `ready` 신호로 데이터 수신을 제어하면서 입력 단계에서 2클럭 단위로 좌표를 비교합니다. 필요한 좌표만 저장해 중간 버퍼와 제어 로직을 줄였습니다.

| Target RAM 자원 | 초기 설계 | 개선 설계 | 감소율 |
| --- | ---: | ---: | ---: |
| BRAM | 21 | 13 | **38.1%** |
| CLB LUT | 1,451 | 1,107 | 23.7% |
| CLB FF | 657 | 501 | 23.7% |
| CARRY8 | 16 | 16 | 0% |

### FFT 대기 시간과 데이터 유실 분석

Vivado ILA로 FFT IP 앞뒤의 대기 구간과 데이터 유실 지점을 확인했습니다. FFT 처리와 버퍼 접근이 겹치도록 파이프라닝 모드로 구성하고, 후단이 일시 정지할 때 데이터가 유실되지 않도록 Doppler FFT IP를 Non-Realtime 모드로 설정했습니다.

### 듀얼 코어에서 인터럽트 분리

CPU 0은 PC에서 받은 데이터를 AXI DMA를 통해 PL로 전달합니다. CPU 1은 메모리에 저장된 검출 결과를 읽고 Angle FFT를 수행합니다. CPU 0은 CPU 1에서 받은 결과를 UDP로 PC에 전송합니다.

Ethernet 수신 중 시스템이 멈추는 현상을 GIC 레지스터에서 추적해 인터럽트 ID별로 처리 함수를 분리했습니다.

## 소스 코드

| 경로 | 내용 |
| --- | --- |
| [pl/](./pl/) | Verilog RTL, 채널 분배, 데이터 흐름 제어, 검출 결과 선택 |
| [ps/](./ps/) | C 기반 듀얼 코어 제어, Ethernet 통신, DMA, 각도 연산 |
| [matlab/](./matlab/) | 데이터 파싱, UDP 통신, 결과 시각화 |

주요 설계 범위는 FPGA 데이터 경로와 제어 RTL, 검출 좌표 선택 로직, 듀얼 코어 연동입니다. FFT와 DMA에는 Vivado IP를 사용했습니다. MATLAB 코드는 기존 프로젝트1의 IWR1843BOOST 파싱 코드를 바탕으로 AI의 도움을 받아 작성했습니다.

<details>
<summary>Vivado 및 Vitis 설정 메모</summary>

- 보드는 ZCU104이며 PL 기준 클럭은 100 MHz입니다.
- FFT IP 설정은 Natural Order 출력과 스케일링을 사용합니다. 기존 설계에서는 구성 채널의 `TVALID`를 1로 설정했습니다. 아래 구성 데이터는 해당 IP 설정을 기준으로 합니다.

| FFT 길이 | 구성 데이터 |
| --- | --- |
| 128 | `0x2AAB` |
| 256 | `0x00AAAB` |

- 두 코어의 ELF가 동일한 메모리 영역에 배치되지 않도록 각 링커 스크립트에서 주소 범위를 확인합니다.

</details>

## 남은 병목

현재 32비트 DMA 입력 경로가 네 개의 Range FFT에 데이터를 순차적으로 공급합니다. 다음 실험에서는 입력 폭을 128비트로 확장해 채널별 대기 시간과 프레임 처리 시간이 얼마나 줄어드는지 측정할 계획입니다.
