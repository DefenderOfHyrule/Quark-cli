#ifndef USB_TRANSPORT_H
#define USB_TRANSPORT_H

#include <stdbool.h>
#include <stddef.h>

#include "transport.h"

#define USB_QUARK_VENDOR_ID  0x057E
#define USB_QUARK_PRODUCT_ID 0x3000

#define USB_DEVICE_ID_LEN 64
#define USB_APP_NAME_LEN  32
#define USB_STR_LEN        64

typedef struct usb_device usb_device_t;

typedef struct {
    char device_id[USB_DEVICE_ID_LEN];
    char app_name[USB_APP_NAME_LEN];
    char version[USB_STR_LEN];
    char console_id[USB_STR_LEN];
    bool is_dev_build;
} usb_device_info_t;

bool usb_device_present(void);

bool usb_self_test(int *out_count, char *err, size_t errlen);

int usb_open_all_new(const char known_ids[][USB_DEVICE_ID_LEN], int known_count,
                      usb_device_t *out_devices[], usb_device_info_t out_info[],
                      int max_out);

void usb_device_close(usb_device_t *dev);

void usb_device_get_transport(usb_device_t *dev, quark_transport_t *t);

typedef void (*usb_log_cb)(const char *line);
void usb_transport_set_log_cb(usb_log_cb cb);

#endif
