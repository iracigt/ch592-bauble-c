#ifndef __LOG_H__
#define __LOG_H__

#include <stdio.h>

#define LOG_LEVEL_NONE  0
#define LOG_LEVEL_ERROR 1
#define LOG_LEVEL_WARN  2
#define LOG_LEVEL_INFO  3
#define LOG_LEVEL_DEBUG 4
#define LOG_LEVEL_TRACE 5

/// Messages above this level are compiled out entirely.
/// Override on the command line with -DLOG_LEVEL=LOG_LEVEL_DEBUG
#ifndef LOG_LEVEL
#define LOG_LEVEL LOG_LEVEL_INFO
#endif

/// Tag prepended to every message. Define per translation unit, before
/// including this header, to name the subsystem doing the logging.
#ifndef LOG_TAG
#define LOG_TAG "?"
#endif

#define LOG(level, tag, fmt, ...) \
    do { \
        if(LOG_LEVEL >= (level)) { \
            printf("[" tag "] " LOG_TAG ": " fmt "\n" __VA_OPT__(,) __VA_ARGS__); \
        } \
    } while(0)

#define LOG_ERROR(fmt, ...) LOG(LOG_LEVEL_ERROR, "E", fmt __VA_OPT__(,) __VA_ARGS__)
#define LOG_WARN(fmt, ...)  LOG(LOG_LEVEL_WARN,  "W", fmt __VA_OPT__(,) __VA_ARGS__)
#define LOG_INFO(fmt, ...)  LOG(LOG_LEVEL_INFO,  "I", fmt __VA_OPT__(,) __VA_ARGS__)
#define LOG_DEBUG(fmt, ...) LOG(LOG_LEVEL_DEBUG, "D", fmt __VA_OPT__(,) __VA_ARGS__)
#define LOG_TRACE(fmt, ...) LOG(LOG_LEVEL_TRACE, "T", fmt __VA_OPT__(,) __VA_ARGS__)

/// Log a buffer as hex, one line, at the given level
#define LOG_HEX(level, tag, name, buf, len) \
    do { \
        if(LOG_LEVEL >= (level)) { \
            printf("[" tag "] " LOG_TAG ": %s:", (name)); \
            for(unsigned _i = 0; _i < (unsigned)(len); _i++) { \
                printf(" %02x", ((const uint8_t *)(buf))[_i]); \
            } \
            printf("\n"); \
        } \
    } while(0)

#define LOG_HEX_DEBUG(name, buf, len) LOG_HEX(LOG_LEVEL_DEBUG, "D", name, buf, len)
#define LOG_HEX_TRACE(name, buf, len) LOG_HEX(LOG_LEVEL_TRACE, "T", name, buf, len)

#endif
