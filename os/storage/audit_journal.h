#ifndef PROJECT141_AUDIT_JOURNAL_H
#define PROJECT141_AUDIT_JOURNAL_H

#include "raw_journal.h"

/* Audit events are stored as journal record type 0x41554454 ("AUDT"). */
#define P141_JOURNAL_RECORD_AUDIT 0x41554454u

int p141_audit_journal_restore(struct p141_journal *journal);
int p141_audit_journal_commit_pending(struct p141_journal *journal);

#endif
