/*
 * Leak regression for the PDF view handle layer.
 *
 * The acceptance check in docs/plan/PDF_ENGINE_OPTIMIZATION.md asks for an
 * isolated process that warms up and then runs 1,000 open/close cycles without
 * a handle count that grows with the number of cycles. Before 0.61.0 the file
 * source was never closed, so every qw_pdf_view_open_file() leaked one handle
 * (one file descriptor on POSIX) and the document stayed open on Windows.
 *
 * One "sample" line is printed per 100 rounds, so a regression can be read off
 * the log without a debugger. Exit status is non-zero when the count grows.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <windows.h>
#include <psapi.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

#include "quirewise/pdf_view/pdf_view.h"

#define ROUNDS 1000
#define SAMPLE_EVERY 100
/* CRT and stdio may open a handle lazily during warm-up; anything above this
 * is a leak that scales with the cycle count. */
#define HANDLE_ALLOWANCE 2

static int failures;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "pdf_view_leak_test: %s\n", message);
    }
}

static const char *data_dir(void) {
    const char *dir = getenv("QW_PDF_VIEW_DATA_DIR");
    return dir != NULL ? dir : ".";
}

/* Current handle count, or -1 when the platform offers no cheap counter. */
static long sample_handles(void) {
#if defined(_WIN32)
    DWORD count = 0;
    if (!GetProcessHandleCount(GetCurrentProcess(), &count)) {
        return -1;
    }
    return (long)count;
#else
#if defined(__APPLE__)
    DIR *dir = opendir("/dev/fd");
#else
    DIR *dir = opendir("/proc/self/fd");
#endif
    long count = 0;
    struct dirent *entry;
    if (dir == NULL) {
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        ++count;
    }
    closedir(dir);
    return count;
#endif
}

/* Private bytes, or -1 when unavailable. Reported, not asserted tightly. */
static long sample_private_bytes(void) {
#if defined(_WIN32)
    PROCESS_MEMORY_COUNTERS_EX counters;
    memset(&counters, 0, sizeof(counters));
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(GetCurrentProcess(),
                              (PROCESS_MEMORY_COUNTERS *)&counters,
                              sizeof(counters))) {
        return -1;
    }
    return (long)(counters.PrivateUsage / 1024u);
#else
    return -1;
#endif
}

static void report(const char *phase, int round, long handles, long private_kb) {
    if (private_kb >= 0) {
        printf("sample phase=%s round=%d handles=%ld private_kb=%ld\n", phase,
               round, handles, private_kb);
    } else {
        printf("sample phase=%s round=%d handles=%ld\n", phase, round, handles);
    }
}

static int temp_exists(const char *path) {
    if (path == NULL) {
        return 0;
    }
#if defined(_WIN32)
    return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
#else
    return access(path, F_OK) == 0;
#endif
}

static void remove_temp(const char *path) {
    if (path == NULL) {
        return;
    }
#if defined(_WIN32)
    DeleteFileA(path);
#else
    unlink(path);
#endif
}

/* Copies `name` from the fixture directory into a private temporary file and
 * returns the malloc-owned path, or NULL. The caller owns both the heap string
 * and the file it names; release_temp() releases both. */
static char *temp_copy(const char *name) {
    char source[1024];
    char path[1024];
    snprintf(source, sizeof(source), "%s/%s", data_dir(), name);
    path[0] = '\0';
#if defined(_WIN32)
    if (GetTempFileNameA(".", "qwl", 0, path) == 0) {
        return NULL;
    }
    if (!CopyFileA(source, path, FALSE)) {
        DeleteFileA(path);
        return NULL;
    }
#else
    {
        FILE *input;
        FILE *output;
        char buffer[8192];
        size_t got;
        strncpy(path, "/tmp/qwlXXXXXX", sizeof(path) - 1u);
        int fd = mkstemp(path);
        if (fd < 0) {
            return NULL;
        }
        input = fopen(source, "rb");
        output = fdopen(fd, "wb");
        if (input == NULL || output == NULL) {
            if (input != NULL) fclose(input);
            if (output != NULL) {
                fclose(output);
            } else {
                close(fd);
                unlink(path);
            }
            return NULL;
        }
        while ((got = fread(buffer, 1u, sizeof(buffer), input)) > 0u) {
            if (fwrite(buffer, 1u, got, output) != got) {
                fclose(input);
                fclose(output);
                unlink(path);
                return NULL;
            }
        }
        fclose(input);
        fclose(output);
    }
#endif
    {
        size_t length = strlen(path);
        char *owned = (char *)malloc(length + 1u);
        if (owned == NULL) {
            remove_temp(path);
            return NULL;
        }
        memcpy(owned, path, length + 1u);
        return owned;
    }
}

/* Drops the malloc-owned path and the temporary file it names, then checks
 * that the file is really gone so a leaked open handle cannot hide behind a
 * successful process exit. */
static void release_temp(char **path) {
    if (path == NULL || *path == NULL) {
        return;
    }
    remove_temp(*path);
    check(!temp_exists(*path), "temporary copy is removed");
    free(*path);
    *path = NULL;
}

/* One successful open/close cycle, plus the failure paths that must also
 * release everything they acquired. */
static void plain_round(const char *path) {
    QwPdfViewDoc *doc = NULL;
    QwPdfViewOptions options;

    qw_pdf_view_options_init(&options);
    check(qw_pdf_view_open_file(path, &options, &doc, NULL) == QW_STATUS_OK,
          "open succeeds during the leak loop");
    if (doc != NULL) {
        check(qw_pdf_view_page_count(doc) == 1u, "page count during the loop");
        qw_pdf_view_close(doc);
    }
}

static void budget_round(const char *path) {
    QwPdfViewDoc *doc = NULL;
    QwPdfViewOptions options;

    qw_pdf_view_options_init(&options);
    options.limits.max_bytes = 1u;
    check(qw_pdf_view_open_file(path, &options, &doc, NULL) ==
              QW_STATUS_ERR_RESOURCE_LIMIT,
          "byte budget rejects during the leak loop");
    check(doc == NULL, "rejected open leaves no handle");
}

static void missing_round(const char *missing) {
    QwPdfViewDoc *doc = NULL;
    check(qw_pdf_view_open_file(missing, NULL, &doc, NULL) == QW_STATUS_ERR_IO,
          "missing input fails during the leak loop");
    check(doc == NULL, "failed open leaves no handle");
}

/* Exercises the reopen path, where the old document and the parse attempt are
 * both torn down. A double release here would corrupt or crash the loop. */
static void unlock_round(const char *path) {
    QwPdfViewDoc *doc = NULL;

    check(qw_pdf_view_open_file(path, NULL, &doc, NULL) == QW_STATUS_OK,
          "encrypted file opens during the reopen loop");
    if (doc == NULL) {
        return;
    }
    check(qw_pdf_view_lock_state(doc) == QW_PDF_VIEW_LOCKED,
          "encrypted starts locked");
    check(qw_pdf_view_unlock(doc, "wrong", NULL) == QW_STATUS_ERR_SECURITY,
          "wrong password rejects during the reopen loop");
    check(qw_pdf_view_unlock(doc, "secret", NULL) == QW_STATUS_OK,
          "correct password unlocks during the reopen loop");
    check(qw_pdf_view_page_count(doc) == 1u, "unlocked page count");
    qw_pdf_view_close(doc);
}

int main(void) {
    char missing[1024] = "qw-leak-test-no-such-directory/no-such-file.pdf";
    char *plain = NULL;
    char *encrypted = NULL;
    char *other = NULL;
    long baseline;
    long end;
    long start_private;
    int round;

    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    plain = temp_copy("cropbox.pdf");
    encrypted = temp_copy("encrypted-rc4.pdf");
    other = temp_copy("rotated.pdf");
    check(plain != NULL, "temporary copy of cropbox.pdf");
    check(encrypted != NULL, "temporary copy of encrypted-rc4.pdf");
    check(other != NULL, "temporary copy of rotated.pdf");
    if (plain == NULL || encrypted == NULL || other == NULL) {
        release_temp(&plain);
        release_temp(&encrypted);
        release_temp(&other);
        return 1;
    }

    /* Warm up the CRT, the arena allocator and the stdio pool. */
    for (round = 0; round < 8; ++round) {
        plain_round(plain);
    }
    baseline = sample_handles();
    start_private = sample_private_bytes();
    check(baseline >= 0, "handle counter available");
    printf("baseline handles=%ld rounds=%d\n", baseline, ROUNDS);
    report("plain", 0, baseline, start_private);

    for (round = 1; round <= ROUNDS; ++round) {
        plain_round(plain);
        if (round % 5 == 0) {
            budget_round(plain);
        }
        if (round % 5 == 0) {
            missing_round(missing);
        }
        if (round % SAMPLE_EVERY == 0) {
            report("plain", round, sample_handles(), sample_private_bytes());
        }
    }

    end = sample_handles();
    if (baseline >= 0 && end >= 0) {
        printf("plain_cycles=%d handles_start=%ld handles_end=%ld delta=%ld\n",
               ROUNDS, baseline, end, end - baseline);
        check(end - baseline <= HANDLE_ALLOWANCE,
              "handle count does not grow with the cycle count");
    }
    {
        long end_private = sample_private_bytes();
        if (start_private >= 0 && end_private >= 0) {
            printf("private_kb_start=%ld private_kb_end=%ld delta_kb=%ld\n",
                   start_private, end_private, end_private - start_private);
        }
    }

    /* Reopen path: old document, failed attempt and successful attempt are all
     * released once per round. */
    baseline = sample_handles();
    for (round = 1; round <= 200; ++round) {
        unlock_round(encrypted);
        if (round % 50 == 0) {
            report("unlock", round, sample_handles(), sample_private_bytes());
        }
    }
    end = sample_handles();
    if (baseline >= 0 && end >= 0) {
        printf("unlock_cycles=200 handles_start=%ld handles_end=%ld delta=%ld\n",
               baseline, end, end - baseline);
        check(end - baseline <= HANDLE_ALLOWANCE,
              "reopen cycles release the attempted documents");
    }

    /* Several distinct documents opened together, then closed in a different
     * order: each snapshot is released exactly once. */
    baseline = sample_handles();
    for (round = 1; round <= 100; ++round) {
        QwPdfViewDoc *first = NULL;
        QwPdfViewDoc *second = NULL;
        QwPdfViewDoc *third = NULL;
        check(qw_pdf_view_open_file(plain, NULL, &first, NULL) == QW_STATUS_OK,
              "distinct set: first document opens");
        check(qw_pdf_view_open_file(other, NULL, &second, NULL) == QW_STATUS_OK,
              "distinct set: second document opens");
        check(qw_pdf_view_open_file(encrypted, NULL, &third, NULL) ==
                  QW_STATUS_OK,
              "distinct set: third document opens");
        qw_pdf_view_close(second);
        qw_pdf_view_close(third);
        qw_pdf_view_close(first);
    }
    end = sample_handles();
    if (baseline >= 0 && end >= 0) {
        printf("distinct_cycles=100 handles_start=%ld handles_end=%ld delta=%ld\n",
               baseline, end, end - baseline);
        check(end - baseline <= HANDLE_ALLOWANCE,
              "distinct documents do not leak handles");
    }

    release_temp(&plain);
    release_temp(&encrypted);
    release_temp(&other);

    if (failures != 0) {
        fprintf(stderr, "pdf_view_leak_test: %d failure(s)\n", failures);
        return 1;
    }
    puts("pdf_view_leak_test: no handle growth");
    return 0;
}
