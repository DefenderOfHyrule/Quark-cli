#ifndef LIBUSB_SHIM_H
#define LIBUSB_SHIM_H

#include <libusb.h>

#ifdef __APPLE__

#include <stdbool.h>
#include <stddef.h>

#include "libusb_macos_embed.h"

extern __typeof__(libusb_init)                          *p_libusb_init;
extern __typeof__(libusb_exit)                           *p_libusb_exit;
extern __typeof__(libusb_get_device_list)                *p_libusb_get_device_list;
extern __typeof__(libusb_free_device_list)                *p_libusb_free_device_list;
extern __typeof__(libusb_get_device_descriptor)           *p_libusb_get_device_descriptor;
extern __typeof__(libusb_get_bus_number)                  *p_libusb_get_bus_number;
extern __typeof__(libusb_get_device_address)               *p_libusb_get_device_address;
extern __typeof__(libusb_open)                             *p_libusb_open;
extern __typeof__(libusb_close)                            *p_libusb_close;
extern __typeof__(libusb_get_string_descriptor_ascii)      *p_libusb_get_string_descriptor_ascii;
extern __typeof__(libusb_set_auto_detach_kernel_driver)    *p_libusb_set_auto_detach_kernel_driver;
extern __typeof__(libusb_set_configuration)                *p_libusb_set_configuration;
extern __typeof__(libusb_claim_interface)                  *p_libusb_claim_interface;
extern __typeof__(libusb_release_interface)                *p_libusb_release_interface;
extern __typeof__(libusb_clear_halt)                        *p_libusb_clear_halt;
extern __typeof__(libusb_bulk_transfer)                    *p_libusb_bulk_transfer;
extern __typeof__(libusb_error_name)                       *p_libusb_error_name;

#define libusb_init                          p_libusb_init
#define libusb_exit                          p_libusb_exit
#define libusb_get_device_list                p_libusb_get_device_list
#define libusb_free_device_list               p_libusb_free_device_list
#define libusb_get_device_descriptor          p_libusb_get_device_descriptor
#define libusb_get_bus_number                 p_libusb_get_bus_number
#define libusb_get_device_address             p_libusb_get_device_address
#define libusb_open                           p_libusb_open
#define libusb_close                          p_libusb_close
#define libusb_get_string_descriptor_ascii    p_libusb_get_string_descriptor_ascii
#define libusb_set_auto_detach_kernel_driver  p_libusb_set_auto_detach_kernel_driver
#define libusb_set_configuration              p_libusb_set_configuration
#define libusb_claim_interface                p_libusb_claim_interface
#define libusb_release_interface              p_libusb_release_interface
#define libusb_clear_halt                     p_libusb_clear_halt
#define libusb_bulk_transfer                  p_libusb_bulk_transfer
#define libusb_error_name                     p_libusb_error_name

#endif

#endif
