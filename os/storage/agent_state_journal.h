#ifndef PROJECT141_AGENT_STATE_JOURNAL_H
#define PROJECT141_AGENT_STATE_JOURNAL_H

#include "raw_journal.h"

/* Append-only snapshots of the native task plan. A snapshot is accepted only
 * when its fingerprint matches the exact ordered plan received from gateway. */
#define P141_JOURNAL_RECORD_AGENT_PLAN 0x41505354u /* "APST" */

int p141_agent_state_journal_restore(struct p141_journal *journal);
int p141_agent_state_journal_save(struct p141_journal *journal);

#endif
