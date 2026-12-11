#pragma once

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#if defined(EE_ORC_BUILD)
#define EE_ORC_API __declspec(dllexport)
#else
#define EE_ORC_API __declspec(dllimport)
#endif
#else
#define EE_ORC_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

// Single-threaded, caller-owned session. Never call a returned entry after
// destroying its session. The caller owns the helper ABI and code admission.
typedef struct s_ee_orc_session s_ee_orc_session;
typedef struct s_ee_orc_import
{
    const char* m_name;
    uintptr_t m_address;
} s_ee_orc_import;

EE_ORC_API s_ee_orc_session* ee_orc_create(
    unsigned opt, const s_ee_orc_import* imports, size_t count,
    char* error, size_t error_size);
// Explicit trusted local cache directory; nullptr disables disk caching.
EE_ORC_API s_ee_orc_session* ee_orc_create_cached(
    unsigned opt, const s_ee_orc_import* imports, size_t count, const char* directory,
    char* error, size_t error_size);
EE_ORC_API uintptr_t ee_orc_compile(
    s_ee_orc_session* session, uint32_t pc, const char* symbol,
    const char* ir, size_t ir_size, char* error, size_t error_size);
EE_ORC_API int ee_orc_cache_counts(const s_ee_orc_session* session,
    size_t* hits, size_t* misses, size_t* writes);
#ifdef EE_ORC_EXPERIMENTAL_IR_PGO
// Development build only. Stop executing all guest entries before export.
// Training never reads or writes the disk object cache.
EE_ORC_API s_ee_orc_session* ee_orc_create_training(
    unsigned opt, const s_ee_orc_import* imports, size_t count,
    char* error, size_t error_size);
EE_ORC_API int ee_orc_write_training_profile(s_ee_orc_session* session,
    const char* path, char* error, size_t error_size);
#endif
EE_ORC_API void ee_orc_destroy(s_ee_orc_session* session);

#ifdef __cplusplus
}
#endif
