// Copyright (c) 2026 ABDELHABIB ABATIOU. All Rights Reserved.
// Proprietary Software: MOP® Router OS.
// Contact: [abdelhabibabatiou6@gmail.com](mailto:abdelhabibabatiou6@gmail.com) | +212 712 72 60 81
#include <stdint.h>

uint64_t syscall_dispatch_ext(uint64_t number, uint64_t arg1,
                              uint64_t arg2, uint64_t arg3)
{
    (void)number;
    (void)arg1;
    (void)arg2;
    (void)arg3;
    return UINT64_MAX;
}
