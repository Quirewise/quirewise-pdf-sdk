/*
 * Cooperative cancellation tokens and the single-operation lifecycle.
 *
 * A token is a small atomic flag. Render and raster internals poll the token
 * bound to the calling thread, so a request from another thread stops a long
 * call at the next checkpoint without tearing down the document handle.
 *
 * Operations wrap a token with a process-unique id and a state machine:
 *   QUEUED -> RUNNING -> COMPLETED | CANCELLED | FAILED
 *   QUEUED -> CANCELLED (cancel requested before the call starts)
 * The table is fixed-size; finished entries are recycled when it fills up.
 */

#include "quirewise/pdf_view/pdf_view.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER)
#  define QW_TLS __declspec(thread)
#else
#  define QW_TLS _Thread_local
#endif

struct QwPdfViewCancel {
    atomic_int requested;
};

static QW_TLS QwPdfViewCancel *qw_cancel_current;

QwPdfViewCancel *qw_pdf_view_cancel_create(void) {
    QwPdfViewCancel *cancel = (QwPdfViewCancel *)malloc(sizeof(*cancel));
    if (cancel != NULL) {
        atomic_init(&cancel->requested, 0);
    }
    return cancel;
}

void qw_pdf_view_cancel_request(QwPdfViewCancel *cancel) {
    if (cancel != NULL) {
        atomic_store_explicit(&cancel->requested, 1, memory_order_release);
    }
}

int qw_pdf_view_cancel_requested(const QwPdfViewCancel *cancel) {
    if (cancel == NULL) {
        return 0;
    }
    return atomic_load_explicit(&cancel->requested, memory_order_acquire) != 0;
}

void qw_pdf_view_cancel_destroy(QwPdfViewCancel *cancel) {
    free(cancel);
}

int qw_pdf_view_cancel_poll(void) {
    QwPdfViewCancel *cancel = qw_cancel_current;
    if (cancel == NULL) {
        return 0;
    }
    return atomic_load_explicit(&cancel->requested, memory_order_relaxed) != 0;
}

QwPdfViewCancel *qw_pdf_view_cancel_enter(QwPdfViewCancel *cancel) {
    QwPdfViewCancel *previous = qw_cancel_current;
    qw_cancel_current = cancel;
    return previous;
}

void qw_pdf_view_cancel_leave(QwPdfViewCancel *previous) {
    qw_cancel_current = previous;
}

/* ------------------------------------------------------------------ */
/* Operation registry                                                  */

#define QW_OPS_SLOTS 64u

typedef struct QwPdfViewOpSlot {
    atomic_ullong id;
    atomic_int state;
    atomic_int status;
    atomic_int requested;
    QwPdfViewCancel *token;
} QwPdfViewOpSlot;

static QwPdfViewOpSlot g_ops[QW_OPS_SLOTS];
static atomic_ullong g_next_op_id = 1u;
static atomic_flag g_ops_lock = ATOMIC_FLAG_INIT;

static void qw_ops_lock(void) {
    while (atomic_flag_test_and_set_explicit(&g_ops_lock,
                                             memory_order_acquire)) {
        /* spin: the lock only covers slot allocation and release */
    }
}

static void qw_ops_unlock(void) {
    atomic_flag_clear_explicit(&g_ops_lock, memory_order_release);
}

static QwPdfViewOpSlot *qw_op_find(QwPdfViewOpId op) {
    size_t i;
    if (op == QW_PDF_VIEW_OP_NONE) {
        return NULL;
    }
    for (i = 0u; i < QW_OPS_SLOTS; ++i) {
        if (atomic_load_explicit(&g_ops[i].id, memory_order_acquire) ==
            (unsigned long long)op) {
            return &g_ops[i];
        }
    }
    return NULL;
}

static QwPdfViewOpId qw_next_op_id(void) {
    unsigned long long id = atomic_fetch_add_explicit(
        &g_next_op_id, 1u, memory_order_relaxed);
    if (id == 0u) {
        id = atomic_fetch_add_explicit(&g_next_op_id, 1u,
                                       memory_order_relaxed);
    }
    return (QwPdfViewOpId)id;
}

QwStatus qw_pdf_view_op_open(QwPdfViewOpId *out_op) {
    QwPdfViewOpSlot *slot = NULL;
    QwPdfViewCancel *token;
    size_t i;

    if (out_op == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_op = QW_PDF_VIEW_OP_NONE;
    token = qw_pdf_view_cancel_create();
    if (token == NULL) {
        return QW_STATUS_ERR_OUT_OF_MEMORY;
    }
    qw_ops_lock();
    for (i = 0u; i < QW_OPS_SLOTS; ++i) {
        if (atomic_load_explicit(&g_ops[i].id, memory_order_relaxed) == 0u) {
            slot = &g_ops[i];
            break;
        }
    }
    if (slot == NULL) {
        for (i = 0u; i < QW_OPS_SLOTS; ++i) {
            int state = atomic_load_explicit(&g_ops[i].state,
                                             memory_order_acquire);
            if (state == QW_PDF_VIEW_OP_STATE_COMPLETED ||
                state == QW_PDF_VIEW_OP_STATE_CANCELLED ||
                state == QW_PDF_VIEW_OP_STATE_FAILED) {
                slot = &g_ops[i];
                qw_pdf_view_cancel_destroy(slot->token);
                slot->token = NULL;
                break;
            }
        }
    }
    if (slot == NULL) {
        qw_ops_unlock();
        qw_pdf_view_cancel_destroy(token);
        return QW_STATUS_ERR_RESOURCE_LIMIT;
    }
    {
        QwPdfViewOpId id = qw_next_op_id();
        atomic_store_explicit(&slot->state, QW_PDF_VIEW_OP_STATE_QUEUED,
                              memory_order_relaxed);
        atomic_store_explicit(&slot->status, QW_STATUS_OK,
                              memory_order_relaxed);
        atomic_store_explicit(&slot->requested, 0, memory_order_relaxed);
        slot->token = token;
        atomic_store_explicit(&slot->id, (unsigned long long)id,
                              memory_order_release);
        *out_op = id;
    }
    qw_ops_unlock();
    return QW_STATUS_OK;
}

int qw_pdf_view_op_cancel(QwPdfViewOpId op) {
    QwPdfViewOpSlot *slot;
    int previous_request;
    int state;
    int result;

    if (op == QW_PDF_VIEW_OP_NONE) {
        return -1;
    }
    /* Hold the registry lock while touching the slot's token: release and
     * eviction destroy the token under the same lock, and a finished
     * operation may otherwise be recycled underneath this call. */
    qw_ops_lock();
    slot = qw_op_find(op);
    if (slot == NULL) {
        qw_ops_unlock();
        return QW_PDF_VIEW_CANCEL_UNKNOWN_OP;
    }
    if (slot->token != NULL) {
        qw_pdf_view_cancel_request(slot->token);
    }
    previous_request = atomic_exchange_explicit(&slot->requested, 1,
                                                memory_order_acq_rel);
    for (;;) {
        state = atomic_load_explicit(&slot->state, memory_order_acquire);
        if (state == QW_PDF_VIEW_OP_STATE_QUEUED) {
            int expected = QW_PDF_VIEW_OP_STATE_QUEUED;
            if (atomic_compare_exchange_strong_explicit(
                    &slot->state, &expected,
                    QW_PDF_VIEW_OP_STATE_CANCELLED, memory_order_acq_rel,
                    memory_order_acquire)) {
                atomic_store_explicit(&slot->status,
                                      QW_STATUS_ERR_CANCELLED,
                                      memory_order_release);
                result = previous_request
                             ? QW_PDF_VIEW_CANCEL_ALREADY_REQUESTED
                             : QW_PDF_VIEW_CANCEL_ACCEPTED;
                break;
            }
            continue;
        }
        if (state == QW_PDF_VIEW_OP_STATE_RUNNING) {
            result = previous_request
                         ? QW_PDF_VIEW_CANCEL_ALREADY_REQUESTED
                         : QW_PDF_VIEW_CANCEL_ACCEPTED;
            break;
        }
        if (state == QW_PDF_VIEW_OP_STATE_CANCELLED) {
            result = QW_PDF_VIEW_CANCEL_ALREADY_REQUESTED;
            break;
        }
        if (state == QW_PDF_VIEW_OP_STATE_COMPLETED ||
            state == QW_PDF_VIEW_OP_STATE_FAILED) {
            result = QW_PDF_VIEW_CANCEL_TOO_LATE;
            break;
        }
        result = QW_PDF_VIEW_CANCEL_UNKNOWN_OP;
        break;
    }
    qw_ops_unlock();
    return result;
}

int qw_pdf_view_op_state(QwPdfViewOpId op, int *out_state, int *out_status) {
    QwPdfViewOpSlot *slot;
    if (out_state == NULL) {
        return -1;
    }
    *out_state = QW_PDF_VIEW_OP_STATE_UNKNOWN;
    if (out_status != NULL) {
        *out_status = QW_STATUS_OK;
    }
    slot = qw_op_find(op);
    if (slot == NULL) {
        return 1;
    }
    *out_state = atomic_load_explicit(&slot->state, memory_order_acquire);
    if (out_status != NULL) {
        *out_status = atomic_load_explicit(&slot->status,
                                           memory_order_acquire);
    }
    return 0;
}

int qw_pdf_view_op_release(QwPdfViewOpId op) {
    QwPdfViewOpSlot *slot;
    QwPdfViewCancel *token = NULL;
    int state;

    if (op == QW_PDF_VIEW_OP_NONE) {
        return QW_PDF_VIEW_RELEASE_UNKNOWN;
    }
    qw_ops_lock();
    slot = qw_op_find(op);
    if (slot == NULL) {
        qw_ops_unlock();
        return QW_PDF_VIEW_RELEASE_UNKNOWN;
    }
    state = atomic_load_explicit(&slot->state, memory_order_acquire);
    if (state == QW_PDF_VIEW_OP_STATE_RUNNING) {
        qw_ops_unlock();
        return QW_PDF_VIEW_RELEASE_BUSY;
    }
    if (state == QW_PDF_VIEW_OP_STATE_QUEUED) {
        int expected = QW_PDF_VIEW_OP_STATE_QUEUED;
        if (!atomic_compare_exchange_strong_explicit(
                &slot->state, &expected, QW_PDF_VIEW_OP_STATE_CANCELLED,
                memory_order_acq_rel, memory_order_acquire)) {
            qw_ops_unlock();
            return QW_PDF_VIEW_RELEASE_BUSY;
        }
    }
    token = slot->token;
    slot->token = NULL;
    atomic_store_explicit(&slot->id, 0u, memory_order_release);
    atomic_store_explicit(&slot->state, QW_PDF_VIEW_OP_STATE_UNKNOWN,
                          memory_order_relaxed);
    atomic_store_explicit(&slot->status, QW_STATUS_OK, memory_order_relaxed);
    atomic_store_explicit(&slot->requested, 0, memory_order_relaxed);
    qw_ops_unlock();
    qw_pdf_view_cancel_destroy(token);
    return QW_PDF_VIEW_RELEASE_DONE;
}

QwStatus qw_pdf_view_op_enter(QwPdfViewOpId op,
                              QwPdfViewCancel **out_previous) {
    QwPdfViewOpSlot *slot;
    int state;

    if (out_previous == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    *out_previous = NULL;
    slot = qw_op_find(op);
    if (slot == NULL) {
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
    for (;;) {
        state = atomic_load_explicit(&slot->state, memory_order_acquire);
        if (state == QW_PDF_VIEW_OP_STATE_CANCELLED) {
            return QW_STATUS_ERR_CANCELLED;
        }
        if (state == QW_PDF_VIEW_OP_STATE_QUEUED) {
            int expected = QW_PDF_VIEW_OP_STATE_QUEUED;
            if (atomic_compare_exchange_strong_explicit(
                    &slot->state, &expected,
                    QW_PDF_VIEW_OP_STATE_RUNNING, memory_order_acq_rel,
                    memory_order_acquire)) {
                *out_previous = qw_pdf_view_cancel_enter(slot->token);
                return QW_STATUS_OK;
            }
            continue;
        }
        return QW_STATUS_ERR_INVALID_ARGUMENT;
    }
}

void qw_pdf_view_op_leave(QwPdfViewOpId op, QwPdfViewCancel *previous,
                          QwStatus call_status) {
    QwPdfViewOpSlot *slot;
    int final_state;

    qw_pdf_view_cancel_leave(previous);
    slot = qw_op_find(op);
    if (slot == NULL) {
        return;
    }
    final_state = QW_PDF_VIEW_OP_STATE_FAILED;
    if (call_status == QW_STATUS_OK) {
        final_state = QW_PDF_VIEW_OP_STATE_COMPLETED;
    } else if (call_status == QW_STATUS_ERR_CANCELLED) {
        final_state = QW_PDF_VIEW_OP_STATE_CANCELLED;
    }
    atomic_store_explicit(&slot->status, call_status, memory_order_release);
    atomic_store_explicit(&slot->state, final_state, memory_order_release);
}
