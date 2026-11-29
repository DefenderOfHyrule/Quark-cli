#include "usb_transport.h"
#include "libusb_shim.h"
#include "compat_win.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __APPLE__
#  include "libusb_macos_embed.h"
#endif

#define USB_EP_OUT 0x01
#define USB_EP_IN  0x81

struct usb_device {
    libusb_context       *ctx;
    libusb_device_handle *handle;
    char device_id[USB_DEVICE_ID_LEN];
};

static pthread_mutex_t s_ctx_lock = PTHREAD_MUTEX_INITIALIZER;
static libusb_context *s_ctx = NULL;
static usb_log_cb      s_log = NULL;
static char            s_embed_err[256] = { 0 };

static void usb_logf(const char *fmt, ...)
{
    if (!s_log) return;
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    s_log(buf);
}

void usb_transport_set_log_cb(usb_log_cb cb) { s_log = cb; }

static bool ensure_ctx(void)
{
#ifdef __APPLE__
    if (!libusb_macos_embed_ensure_loaded(s_embed_err, sizeof(s_embed_err))) {
        usb_logf("[USB] %s", s_embed_err);
        return false;
    }
#endif
    pthread_mutex_lock(&s_ctx_lock);
    bool ok = true;
    if (!s_ctx) ok = (libusb_init(&s_ctx) == LIBUSB_SUCCESS);
    pthread_mutex_unlock(&s_ctx_lock);
    return ok;
}

bool usb_device_present(void)
{
    if (!ensure_ctx()) return false;

    bool found = false;
    pthread_mutex_lock(&s_ctx_lock);
    libusb_device **list = NULL;
    ssize_t count = libusb_get_device_list(s_ctx, &list);
    for (ssize_t i = 0; i < count; i++) {
        struct libusb_device_descriptor desc;
        if (libusb_get_device_descriptor(list[i], &desc) != LIBUSB_SUCCESS) continue;
        if (desc.idVendor == USB_QUARK_VENDOR_ID && desc.idProduct == USB_QUARK_PRODUCT_ID) {
            found = true;
            break;
        }
    }
    if (list) libusb_free_device_list(list, 1);
    pthread_mutex_unlock(&s_ctx_lock);
    return found;
}

bool usb_self_test(int *out_count, char *err, size_t errlen)
{
    if (!ensure_ctx()) {
#ifdef __APPLE__
        if (err) snprintf(err, errlen, "%s",
            s_embed_err[0] ? s_embed_err : "libusb_init() failed");
#else
        if (err) snprintf(err, errlen, "libusb_init() failed");
#endif
        return false;
    }

    pthread_mutex_lock(&s_ctx_lock);
    libusb_device **list = NULL;
    ssize_t count = libusb_get_device_list(s_ctx, &list);
    if (count < 0) {
        pthread_mutex_unlock(&s_ctx_lock);
        if (err) snprintf(err, errlen, "libusb_get_device_list() failed: %s", libusb_error_name((int)count));
        return false;
    }

    int readable = 0;
    for (ssize_t i = 0; i < count; i++) {
        struct libusb_device_descriptor desc;
        if (libusb_get_device_descriptor(list[i], &desc) == LIBUSB_SUCCESS) readable++;
    }

    if (list) libusb_free_device_list(list, 1);
    pthread_mutex_unlock(&s_ctx_lock);

    if (out_count) *out_count = readable;
    return true;
}

static bool id_known(const char known_ids[][USB_DEVICE_ID_LEN], int known_count, const char *id)
{
    for (int i = 0; i < known_count; i++)
        if (strcmp(known_ids[i], id) == 0) return true;
    return false;
}

static int get_string(libusb_device_handle *h, uint8_t index, char *buf, size_t bufsz)
{
    if (!index) { buf[0] = '\0'; return 0; }
    unsigned char raw[256];
    int len = libusb_get_string_descriptor_ascii(h, index, raw, sizeof(raw) - 1);
    if (len < 0) { buf[0] = '\0'; return -1; }
    raw[len] = '\0';
    snprintf(buf, bufsz, "%s", (char *)raw);
    return len;
}

static void parse_serial(const char *serial, bool *is_dev, char *version, size_t vsz,
                          char *console_id, size_t csz)
{
    *is_dev = false;
    version[0] = '\0';
    console_id[0] = '\0';
    if (!serial[0]) return;

    char work[USB_STR_LEN];
    snprintf(work, sizeof(work), "%s", serial);

    size_t len = strlen(work);
    if (len >= 4 && strcmp(work + len - 4, "-dev") == 0) {
        *is_dev = true;
        work[len - 4] = '\0';
    }

    char *slash = strchr(work, '/');
    if (slash) {
        snprintf(console_id, csz, "%s", slash + 1);
        *slash = '\0';
    }
    snprintf(version, vsz, "%s", work);
}

int usb_open_all_new(const char known_ids[][USB_DEVICE_ID_LEN], int known_count,
                      usb_device_t *out_devices[], usb_device_info_t out_info[],
                      int max_out)
{
    if (!ensure_ctx()) { usb_logf("[USB] libusb context init failed"); return 0; }

    char candidates[8][USB_DEVICE_ID_LEN];
    int  candidate_count = 0;

    pthread_mutex_lock(&s_ctx_lock);
    libusb_device **list = NULL;
    ssize_t count = libusb_get_device_list(s_ctx, &list);

    for (ssize_t i = 0; i < count && candidate_count < 8; i++) {
        struct libusb_device_descriptor desc;
        if (libusb_get_device_descriptor(list[i], &desc) != LIBUSB_SUCCESS) continue;
        if (desc.idVendor != USB_QUARK_VENDOR_ID || desc.idProduct != USB_QUARK_PRODUCT_ID) continue;

        uint8_t bus = libusb_get_bus_number(list[i]);
        uint8_t addr = libusb_get_device_address(list[i]);
        char id[USB_DEVICE_ID_LEN];
        snprintf(id, sizeof(id), "%u:%u", bus, addr);
        if (id_known(known_ids, known_count, id)) continue;

        snprintf(candidates[candidate_count], USB_DEVICE_ID_LEN, "%s", id);
        candidate_count++;
    }

    if (list) libusb_free_device_list(list, 1);
    pthread_mutex_unlock(&s_ctx_lock);

    int opened = 0;
    for (int c = 0; c < candidate_count && opened < max_out; c++) {
        const char *id = candidates[c];

        libusb_context *dev_ctx = NULL;
        if (libusb_init(&dev_ctx) != LIBUSB_SUCCESS) {
            usb_logf("[USB] per-device libusb_init failed for %s", id);
            continue;
        }

        libusb_device **list2 = NULL;
        ssize_t count2 = libusb_get_device_list(dev_ctx, &list2);
        libusb_device *target = NULL;
        struct libusb_device_descriptor desc;
        for (ssize_t i = 0; i < count2; i++) {
            struct libusb_device_descriptor d;
            if (libusb_get_device_descriptor(list2[i], &d) != LIBUSB_SUCCESS) continue;
            if (d.idVendor != USB_QUARK_VENDOR_ID || d.idProduct != USB_QUARK_PRODUCT_ID) continue;
            uint8_t bus = libusb_get_bus_number(list2[i]);
            uint8_t addr = libusb_get_device_address(list2[i]);
            char cand_id[USB_DEVICE_ID_LEN];
            snprintf(cand_id, sizeof(cand_id), "%u:%u", bus, addr);
            if (strcmp(cand_id, id) == 0) { target = list2[i]; desc = d; break; }
        }
        if (!target) {
            if (list2) libusb_free_device_list(list2, 1);
            libusb_exit(dev_ctx);
            continue;
        }

        libusb_device_handle *handle = NULL;
        int rc = libusb_open(target, &handle);
        if (rc == LIBUSB_ERROR_ACCESS) {
            for (int attempt = 0; attempt < 5 && rc == LIBUSB_ERROR_ACCESS; attempt++) {
                usleep(300000);
                rc = libusb_open(target, &handle);
            }
        }
        libusb_free_device_list(list2, 1);

        if (rc != LIBUSB_SUCCESS) {
            usb_logf("[USB] found device at %s but libusb_open failed (%s)", id, libusb_error_name(rc));
            libusb_exit(dev_ctx);
            continue;
        }

#ifdef __FreeBSD__
        libusb_set_auto_detach_kernel_driver(handle, 0);
#else
        libusb_set_auto_detach_kernel_driver(handle, 1);
#endif

        int cfg_rc = libusb_set_configuration(handle, 1);
        if (cfg_rc != LIBUSB_SUCCESS)
            usb_logf("[USB] set_configuration failed for %s (rc=%d), continuing anyway", id, cfg_rc);
        if (libusb_claim_interface(handle, 0) != LIBUSB_SUCCESS) {
            usb_logf("[USB] claim_interface failed for %s", id);
            libusb_close(handle);
            libusb_exit(dev_ctx);
            continue;
        }

        libusb_clear_halt(handle, USB_EP_IN);
        libusb_clear_halt(handle, USB_EP_OUT);

        char product[USB_STR_LEN] = { 0 }, serial[USB_STR_LEN] = { 0 };
        get_string(handle, desc.iProduct, product, sizeof(product));
        get_string(handle, desc.iSerialNumber, serial, sizeof(serial));

        usb_device_info_t info;
        memset(&info, 0, sizeof(info));
        snprintf(info.device_id, sizeof(info.device_id), "%s", id);

        if (strstr(product, "Leaflet"))       snprintf(info.app_name, sizeof(info.app_name), "Leaflet");
        else if (strstr(product, "Goldleaf")) snprintf(info.app_name, sizeof(info.app_name), "Goldleaf");
        else                                  snprintf(info.app_name, sizeof(info.app_name), "Device");

        if (strcmp(info.app_name, "Device") != 0 && serial[0]) {
            parse_serial(serial, &info.is_dev_build, info.version, sizeof(info.version),
                         info.console_id, sizeof(info.console_id));
        }

        usb_device_t *dev = calloc(1, sizeof(*dev));
        dev->ctx    = dev_ctx;
        dev->handle = handle;
        snprintf(dev->device_id, sizeof(dev->device_id), "%s", id);

        out_devices[opened] = dev;
        out_info[opened]    = info;
        opened++;
    }

    return opened;
}

void usb_device_close(usb_device_t *dev)
{
    if (!dev) return;
    if (dev->handle) {
        libusb_release_interface(dev->handle, 0);
        libusb_close(dev->handle);
    }
    if (dev->ctx) {
        libusb_exit(dev->ctx);
    }
    free(dev);
}

static int usb_read(void *ctx, void *buf, int len)
{
    usb_device_t *dev = ctx;
    int transferred = 0;
    int rc = libusb_bulk_transfer(dev->handle, USB_EP_IN, buf, len, &transferred, 0);
    if (rc == LIBUSB_SUCCESS && transferred == len) return 0;
    return -1;
}

static int usb_write(void *ctx, const void *buf, int len)
{
    usb_device_t *dev = ctx;
    int transferred = 0;

    int rc = libusb_bulk_transfer(dev->handle, USB_EP_OUT, (void *)buf, len, &transferred, 0);
    if (rc == LIBUSB_SUCCESS && transferred == len) return 0;
    return -1;
}

void usb_device_get_transport(usb_device_t *dev, quark_transport_t *t)
{
    t->ctx = dev;
    t->read = usb_read;
    t->write = usb_write;
}
