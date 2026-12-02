#ifndef TTS_LOGGER_H
#define TTS_LOGGER_H

#include <iostream>
#include <string>
#include <stdlib.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/syscall.h>

namespace TTSLogger {

/**
 * Utility function for extracting method names
 */
std::string methodName(const std::string& prettyFunction);

#define __METHOD_NAME__ \
    ::TTSLogger::methodName(__PRETTY_FUNCTION__)

/**
 * Logging level with an increasing order of refinement
 * (TRACE_LEVEL = Finest logging)
 */
enum LogLevel {
    FATAL_LEVEL = 0,
    ERROR_LEVEL,
    WARNING_LEVEL,
    INFO_LEVEL,
    VERBOSE_LEVEL,
    TRACE_LEVEL
};

/**
 * Initialize logger
 */
void logger_init();

/**
 * Assert helper
 */
#define TTS_assert(expr) do {                     \
    if (__builtin_expect(expr, true)) {           \
    }                                             \
    else {                                        \
        TTSLOG_ERROR("%s", #expr);                \
    }                                             \
} while (0)

/**
 * Backend logging API
 */
void log(
    LogLevel level,
    const char* func,
    const char* file,
    int line,
    int threadID,
    const char* format,
    ...);

#ifdef USE_RDK_LOGGER

#define _LOG(LEVEL, FORMAT, ...)                 \
    ::TTSLogger::log(                           \
        LEVEL,                                  \
        __func__,                               \
        __FILE__,                               \
        __LINE__,                               \
        0,                                      \
        FORMAT,                                 \
        ##__VA_ARGS__)

#else

#define _LOG(LEVEL, FORMAT, ...)                 \
    ::TTSLogger::log(                           \
        LEVEL,                                  \
        __func__,                               \
        __FILE__,                               \
        __LINE__,                               \
        syscall(__NR_gettid),                   \
        FORMAT,                                 \
        ##__VA_ARGS__)

#endif

#define TTSLOG_TRACE(FMT, ...)   \
    _LOG(::TTSLogger::TRACE_LEVEL, FMT, ##__VA_ARGS__)

#define TTSLOG_VERBOSE(FMT, ...) \
    _LOG(::TTSLogger::VERBOSE_LEVEL, FMT, ##__VA_ARGS__)

#define TTSLOG_INFO(FMT, ...)    \
    _LOG(::TTSLogger::INFO_LEVEL, FMT, ##__VA_ARGS__)

#define TTSLOG_WARNING(FMT, ...) \
    _LOG(::TTSLogger::WARNING_LEVEL, FMT, ##__VA_ARGS__)

#define TTSLOG_ERROR(FMT, ...)   \
    _LOG(::TTSLogger::ERROR_LEVEL, FMT, ##__VA_ARGS__)

#define TTSLOG_FATAL(FMT, ...)   \
    _LOG(::TTSLogger::FATAL_LEVEL, FMT, ##__VA_ARGS__)

} // namespace TTSLogger

#endif // TTS_LOGGER_H