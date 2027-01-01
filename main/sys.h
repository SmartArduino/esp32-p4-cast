// The little the network code needs from the system, so that the same files
// build for the board (FreeRTOS, lwIP) and for the tests on Linux.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// A thread that is never joined. fn may return.
bool sys_thread(const char *name, size_t stack, int priority, void (*fn)(void *), void *arg);
// The same with its stack in internal memory and on the core that Wi-Fi does
// not use, for decoding.
bool sys_thread_fast(const char *name, size_t stack, int priority, void (*fn)(void *), void *arg);
void sys_sleep(uint32_t ms);
uint32_t sys_ms(void);              // since start, wraps after 49 days
uint32_t sys_random(void);
void *sys_alloc(size_t size);       // large buffers, released with free()

// Sockets
bool net_send_all(int fd, const void *data, size_t length);
bool net_recv_all(int fd, void *data, size_t length);
void net_timeouts(int fd, uint32_t receive_ms, uint32_t send_ms);
int net_listen(int port);           // TCP on all addresses, -1 on failure
