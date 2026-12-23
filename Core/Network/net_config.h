/*
 * net_config.h
 * 网络参数宏：静态 IP、MAC、端口、周期及缓冲设置；修改后重新编译下载生效。
 */
#ifndef NET_CONFIG_H
#define NET_CONFIG_H

/* 静态 IPv4 参数：每块板的 MAC 和 IP 必须唯一，端口与对端程序保持一致。 */
#define NET_MAC             {0x02, 0x48, 0x37, 0x50, 0x00, 0x01} /* 本地管理的 MAC，批量使用需逐板区分 */
#define NET_IP              {192, 168, 1, 50}   /* 开发板静态 IP */
#define NET_MASK            {255, 255, 255, 0}  /* 子网掩码 */
#define NET_GATEWAY         {192, 168, 1, 1}    /* 跨网段通信的网关；直连同网段不经过网关 */
#define NET_DNS             {192, 168, 1, 1}    /* DNS 配置，当前业务直接使用 IP，尚不解析域名 */
#define NET_UDP_PEER_IP     {192, 168, 1, 100}  /* 主动状态上报的目标电脑地址 */
#define NET_UDP_LOCAL_PORT  5000U  /* 开发板 UDP 接收端口 */
#define NET_UDP_PEER_PORT   5000U  /* 对端 UDP 接收端口 */
#define NET_UDP_TELEMETRY_PORT 5002U /* FireWater CSV destination port */
#define NET_TCP_PORT        5001U  /* 开发板 TCP 服务端监听端口 */
#define NET_UDP_ENABLE      1      /* 1 开启 UDP，0 关闭 */
#define NET_TCP_ENABLE      1      /* 1 开启 TCP，0 关闭 */
#define NET_STATUS_MS       1000U  /* UDP 周期状态间隔，单位毫秒；0 关闭主动上报 */
#define NET_POLL_MS         1U     /* 网络主循环休眠时间，单位毫秒 */
#define NET_RETRY_MS        1000U  /* 芯片初始化失败后的重试间隔，单位毫秒 */
#define NET_SEND_TIMEOUT_MS 500U   /* UDP 等待发送完成的最长时间，单位毫秒 */
#define NET_TCP_IDLE_MS     30000U /* TCP 无应用收发活动时的关闭时间，单位毫秒 */
#define NET_MAX_PAYLOAD     256U   /* 应用帧最大负载字节数，不包含帧头 */
#define NET_TX_QUEUE_DEPTH  8U     /* UDP 待发送队列可保存的报文数量 */
#define NET_SPI_TIMEOUT_MS  10U    /* 单次 HAL SPI 调用的超时，单位毫秒 */

#endif
