분배 mux - 채널별 fft ip (128) (nature,non real, scaling mode 정도) - 전치 버퍼 - fft ip(256)(동일설정) - cfar ca - 선택 ram - dma 순 config tvalid는 1 config tdata(128) = 0x2AAB config tdata(256) = 0x00AAAB dma는 둘다 256 버스트 맞추면 됨
cpu 0 (이더넷 송수신 전담), cpu1 (dma 송수신 , 각도 fft 관련 데이터 정리와 연산 전담)

matlab은 파싱 & 시각화 & udp 인데 ai가 짜고 파싱만 내가 전에 했던거 기반으로(iwr1843boost 기반) 만들었기에 딱히 코멘트 달게 없음
ram -> mux 구조로 변경 
ai 작성 초안에서의 불필요한 저장로직 제거로 선택 ram의 dram 사용량 최적화 진행 완료
ps에서 링커 스크립트 영역 관련해서 두 elf 파일이 동일한 영역 쓰게 하지말것
pfd는 10^-5 기준으로 함
