#ifndef PORT_NET_ANDROID_H
#define PORT_NET_ANDROID_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The system's HTTPS on Android: http_post_native of net_match.c, with the same arguments and result. */
int PortAndroidNet_Http(const char *url, const char *json, const char *const *headers, char *out, size_t size);

#ifdef __cplusplus
}
#endif

#endif
