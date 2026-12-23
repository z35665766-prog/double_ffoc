# STM32H750 port

Upstream: https://github.com/Wiznet/ioLibrary_Driver

Revision: e1791974e76d0b00cbac9e349ed92477b8d41386 (downloaded 2026-11-17).
Original notices and license.txt are retained. Only Ethernet/wizchip_conf.c,
Ethernet/socket.c and Ethernet/W5500/w5500.c are compiled. Define _WIZCHIP_=5500
for the library and its users (already in EIDE and MDK configurations).

Local change: socket.c includes w5500_port.h. Empty command-register polling
loops and socket OPEN/CLOSE state waits call W5500_WaitSocket(), which yields
and times out after 20 ms, marking a port fault for reset/reinitialization.
Preserve this patch when upgrading the library. The network task is the sole
owner of this library and SPI4; no RTOS interrupt critical section surrounds SPI.

Additional local correction: in recv(), check available RX bytes before returning
SOCK_BUSY for a nonblocking IPv4 socket. Upstream at this revision returned BUSY
even when data was ready, so requests were only drained after the peer closed.

UDP TX uses the official W5500 register/data APIs asynchronously: the library's
sendto() waits for SENDOK or ARP timeout even with SF_IO_NONBLOCK. TCP uses the
official nonblocking socket API. No DMA is used; cache maintenance is unnecessary
for these CPU-driven SPI buffers.

The cloned Git metadata is retained under build/ioLibrary_Driver.git so these
vendor sources can be tracked as ordinary files by a parent repository.
