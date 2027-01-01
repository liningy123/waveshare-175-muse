/*
 * 1.43 (ning): Mint/谷仓 approval card.
 * The chat subscription's approvals.snapshot carries pending approvals:
 * each has an approval_id, a display block (action_description,
 * short_explanation, display_name...) and decision_options (allow_once /
 * deny...). This exposes the first pending approval to the UI so the
 * 1.75 push-card stack can show it as a card with 允许 / 拒绝, and lets
 * the UI submit the chosen decision.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MUSE_APPROVAL_ID_MAX     96
#define MUSE_APPROVAL_TITLE_MAX  80
#define MUSE_APPROVAL_BODY_MAX   420
#define MUSE_APPROVAL_KIND_MAX   24

typedef struct {
    bool valid;                       /* a pending approval is known */
    bool sending;                     /* a decision is on its way */
    uint32_t rev;                     /* bumps whenever the approval changes */
    char id[MUSE_APPROVAL_ID_MAX];
    char title[MUSE_APPROVAL_TITLE_MAX];
    char body[MUSE_APPROVAL_BODY_MAX];
    char allow_kind[MUSE_APPROVAL_KIND_MAX];   /* e.g. "allow_once" */
    char deny_kind[MUSE_APPROVAL_KIND_MAX];    /* e.g. "deny" */
} muse_approval_t;

/* Copy the current pending approval; false when there is none. */
bool muse_approval_snapshot(muse_approval_t *out);

/* Queue a decision (one of the snapshot's allow_kind / deny_kind).
 * Returns false when there is no pending approval or one is already in
 * flight. The send happens on the chat session task. */
bool muse_approval_decide(const char *kind);

#ifdef __cplusplus
}
#endif
