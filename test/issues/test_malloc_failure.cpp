// Test that tinyexr handles malloc failures gracefully via custom allocators.
//
// We override TINYEXR_MALLOC/TINYEXR_CALLOC/TINYEXR_REALLOC to return NULL
// after a configurable number of successful allocations, then verify that
// tinyexr returns proper error codes instead of crashing.

#include <cstdlib>
#include <cstdio>
#include <cstring>

// Allocation-failure injection state.
static int g_alloc_count = 0;
static int g_alloc_fail_after = -1;  // -1 = never fail

static void *counting_malloc(size_t sz) {
  if (g_alloc_fail_after >= 0 && g_alloc_count >= g_alloc_fail_after) {
    return NULL;
  }
  g_alloc_count++;
  return malloc(sz);
}

static void *counting_calloc(size_t nmemb, size_t sz) {
  if (g_alloc_fail_after >= 0 && g_alloc_count >= g_alloc_fail_after) {
    return NULL;
  }
  g_alloc_count++;
  return calloc(nmemb, sz);
}

static void *counting_realloc(void *p, size_t sz) {
  if (g_alloc_fail_after >= 0 && g_alloc_count >= g_alloc_fail_after) {
    return NULL;
  }
  g_alloc_count++;
  return realloc(p, sz);
}

static void counting_free(void *p) {
  free(p);
}

#define TINYEXR_MALLOC(sz)        counting_malloc(sz)
#define TINYEXR_CALLOC(nmemb, sz) counting_calloc(nmemb, sz)
#define TINYEXR_REALLOC(p, sz)    counting_realloc(p, sz)
#define TINYEXR_FREE(p)           counting_free(p)

#define TINYEXR_IMPLEMENTATION
#include "../../tinyexr.h"

static void reset_alloc(int fail_after) {
  g_alloc_count = 0;
  g_alloc_fail_after = fail_after;
}

// Count how many allocations a successful call makes.
static int count_allocs_for_save() {
  reset_alloc(-1);
  float pixels[4] = {1.0f, 0.5f, 0.25f, 1.0f};
  unsigned char *buf = NULL;
  const char *err = NULL;
  int ret = SaveEXRToMemory(&pixels[0], 1, 1, 4, 0, &buf, &err);
  if (ret > 0 && buf) {
    TINYEXR_FREE(buf);
  }
  if (err) FreeEXRErrorMessage(err);
  return g_alloc_count;
}

static int test_save_exr_to_memory_oom() {
  int total_allocs = count_allocs_for_save();
  int failures = 0;
  int crashes = 0;

  printf("  SaveEXRToMemory uses %d allocations normally.\n", total_allocs);

  // Try failing at each allocation point.
  for (int fail_at = 0; fail_at < total_allocs; fail_at++) {
    reset_alloc(fail_at);

    float pixels[4] = {1.0f, 0.5f, 0.25f, 1.0f};
    unsigned char *buf = NULL;
    const char *err = NULL;
    int ret = SaveEXRToMemory(&pixels[0], 1, 1, 4, 0, &buf, &err);

    // Should NOT have succeeded — we forced an allocation failure.
    if (ret > 0) {
      printf("  FAIL: SaveEXRToMemory succeeded when alloc #%d should fail\n", fail_at);
      failures++;
      if (buf) TINYEXR_FREE(buf);
    } else {
      // Good — returned an error code, didn't crash.
    }
    if (err) FreeEXRErrorMessage(err);
  }

  // Verify normal operation still works.
  reset_alloc(-1);
  {
    float pixels[4] = {1.0f, 0.5f, 0.25f, 1.0f};
    unsigned char *buf = NULL;
    const char *err = NULL;
    int ret = SaveEXRToMemory(&pixels[0], 1, 1, 4, 0, &buf, &err);
    if (ret <= 0) {
      printf("  FAIL: SaveEXRToMemory failed with no injection: %d\n", ret);
      failures++;
    }
    if (buf) TINYEXR_FREE(buf);
    if (err) FreeEXRErrorMessage(err);
  }

  (void)crashes;
  return failures;
}

static int test_convert_header_oom() {
  // Test that ParseEXRHeaderFromMemory handles OOM in ConvertHeader.
  // First, make a valid EXR in memory.
  reset_alloc(-1);
  float pixels[4] = {1.0f, 0.5f, 0.25f, 1.0f};
  unsigned char *exr_buf = NULL;
  const char *err = NULL;
  int sz = SaveEXRToMemory(&pixels[0], 1, 1, 4, 0, &exr_buf, &err);
  if (sz <= 0 || !exr_buf) {
    printf("  SKIP: Could not create test EXR data\n");
    if (err) FreeEXRErrorMessage(err);
    return 0;
  }
  if (err) { FreeEXRErrorMessage(err); err = NULL; }

  // Count allocations for a successful parse.
  reset_alloc(-1);
  EXRVersion ver;
  int ret = ParseEXRVersionFromMemory(&ver, exr_buf, sz);
  if (ret != TINYEXR_SUCCESS) {
    printf("  SKIP: ParseEXRVersionFromMemory failed\n");
    TINYEXR_FREE(exr_buf);
    return 0;
  }

  EXRHeader hdr;
  InitEXRHeader(&hdr);
  ret = ParseEXRHeaderFromMemory(&hdr, &ver, exr_buf, sz, &err);
  if (ret != TINYEXR_SUCCESS) {
    printf("  SKIP: ParseEXRHeaderFromMemory failed: %s\n", err ? err : "unknown");
    if (err) FreeEXRErrorMessage(err);
    TINYEXR_FREE(exr_buf);
    return 0;
  }
  FreeEXRHeader(&hdr);
  if (err) { FreeEXRErrorMessage(err); err = NULL; }
  int total_allocs = g_alloc_count;

  printf("  ParseEXRHeaderFromMemory uses %d allocations normally.\n", total_allocs);

  int failures = 0;
  for (int fail_at = 0; fail_at < total_allocs; fail_at++) {
    reset_alloc(fail_at);

    EXRHeader hdr2;
    InitEXRHeader(&hdr2);
    err = NULL;
    ret = ParseEXRHeaderFromMemory(&hdr2, &ver, exr_buf, sz, &err);

    if (ret == TINYEXR_SUCCESS) {
      // Might succeed if the failing alloc wasn't on the parse path.
      FreeEXRHeader(&hdr2);
    }
    // The important thing: no crash.
    if (err) FreeEXRErrorMessage(err);
  }

  // Verify normal operation still works.
  reset_alloc(-1);
  {
    EXRHeader hdr3;
    InitEXRHeader(&hdr3);
    err = NULL;
    ret = ParseEXRHeaderFromMemory(&hdr3, &ver, exr_buf, sz, &err);
    if (ret != TINYEXR_SUCCESS) {
      printf("  FAIL: ParseEXRHeaderFromMemory failed with no injection\n");
      failures++;
    }
    FreeEXRHeader(&hdr3);
    if (err) FreeEXRErrorMessage(err);
  }

  TINYEXR_FREE(exr_buf);
  return failures;
}

static int test_custom_allocator_used() {
  // Verify that custom allocator macros are actually being used.
  reset_alloc(-1);
  g_alloc_count = 0;

  float pixels[4] = {1.0f, 0.5f, 0.25f, 1.0f};
  unsigned char *buf = NULL;
  const char *err = NULL;
  int ret = SaveEXRToMemory(&pixels[0], 1, 1, 4, 0, &buf, &err);

  int allocs = g_alloc_count;
  if (allocs == 0) {
    printf("  FAIL: Custom allocator was never called!\n");
    if (buf) TINYEXR_FREE(buf);
    if (err) FreeEXRErrorMessage(err);
    return 1;
  }
  printf("  Custom allocator was called %d times. OK.\n", allocs);

  if (buf) TINYEXR_FREE(buf);
  if (err) FreeEXRErrorMessage(err);
  (void)ret;
  return 0;
}

int main() {
  int total_failures = 0;

  printf("=== Test: Custom allocator is used ===\n");
  total_failures += test_custom_allocator_used();

  printf("=== Test: SaveEXRToMemory OOM handling ===\n");
  total_failures += test_save_exr_to_memory_oom();

  printf("=== Test: ParseEXRHeaderFromMemory OOM handling ===\n");
  total_failures += test_convert_header_oom();

  printf("\n");
  if (total_failures == 0) {
    printf("All tests passed.\n");
  } else {
    printf("FAILED: %d test(s) failed.\n", total_failures);
  }
  return total_failures;
}
