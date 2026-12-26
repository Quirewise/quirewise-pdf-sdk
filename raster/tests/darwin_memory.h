#ifndef QW_TEST_DARWIN_MEMORY_H
#define QW_TEST_DARWIN_MEMORY_H

#include <mach/mach.h>

static long darwin_resident_kb(long *peak_kb) {
    mach_task_basic_info_data_t info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO,
                  (task_info_t)&info, &count) != KERN_SUCCESS) {
        return -1;
    }
    if (peak_kb != NULL) {
        *peak_kb = (long)(info.resident_size_max / 1024u);
    }
    return (long)(info.resident_size / 1024u);
}

#endif
