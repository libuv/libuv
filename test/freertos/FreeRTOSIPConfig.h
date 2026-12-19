#ifndef FREERTOS_IP_CONFIG_H
#define FREERTOS_IP_CONFIG_H

/* FreeRTOS-Plus-TCP configuration, only used when FREERTOS_PLUS_TCP_PATH is
 * set. See test/freertos/CMakeLists.txt. UDP over the loopback interface, no
 * TCP, DHCP or DNS because libuv doesn't use them.
 */

#define ipconfigBYTE_ORDER                      pdFREERTOS_LITTLE_ENDIAN

#define ipconfigUSE_IPv4                        1
#define ipconfigUSE_IPv6                        1
#define ipconfigUSE_TCP                         0
#define ipconfigUSE_DHCP                        0
#define ipconfigUSE_DNS                         0
#define ipconfigUSE_LOOPBACK                    1

/* For libuv, it's how the IP task wakes up the event loop. */
#define ipconfigSOCKET_HAS_USER_SEMAPHORE       1

/* Enough to have all datagrams of the UDP test in flight at once. */
#define ipconfigNUM_NETWORK_BUFFER_DESCRIPTORS  60
#define ipconfigEVENT_QUEUE_LENGTH              (ipconfigNUM_NETWORK_BUFFER_DESCRIPTORS + 5)

#define ipconfigIP_TASK_PRIORITY                (configMAX_PRIORITIES - 2)
#if defined(__arm__)
#define ipconfigIP_TASK_STACK_SIZE_WORDS        (4 * configMINIMAL_STACK_SIZE)
#else
#define ipconfigIP_TASK_STACK_SIZE_WORDS        (64 * 1024)
#endif

#endif
