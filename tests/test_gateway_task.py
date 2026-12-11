import importlib.util
import pathlib
import sys
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
SERVER_PATH = ROOT / "ai-server" / "server.py"
SPEC = importlib.util.spec_from_file_location("project141_gateway", SERVER_PATH)
gateway = importlib.util.module_from_spec(SPEC)
sys.modules[SPEC.name] = gateway
SPEC.loader.exec_module(gateway)


class TaskValidationTests(unittest.TestCase):
    def setUp(self):
        self.valid = {
            "task_id": "step-1",
            "kind": "inspect",
            "objective": "Inspect the current kernel networking implementation",
            "context": "Use only the supplied source files and report verified facts.",
            "acceptance_criteria": ["List the relevant modules", "Distinguish verified behavior from assumptions"],
            "required_inputs": ["os/kernel/kernel.c", "os/net/tcp.c"],
            "risk_level": "low",
            "execution_mode": "proposal_only",
        }

    def test_accepts_bounded_proposal(self):
        result = gateway.validate_task(self.valid, "step-1", "inspect")
        self.assertEqual(result["task_id"], "step-1")
        self.assertEqual(result["execution_mode"], "proposal_only")

    def test_rejects_identity_change(self):
        with self.assertRaises(gateway.ApiError):
            gateway.validate_task(self.valid, "step-2", "inspect")

    def test_rejects_execution_mode(self):
        value = dict(self.valid, execution_mode="execute")
        with self.assertRaises(gateway.ApiError):
            gateway.validate_task(value, "step-1", "inspect")

    def test_rejects_missing_acceptance_criteria(self):
        value = dict(self.valid, acceptance_criteria=[])
        with self.assertRaises(gateway.ApiError):
            gateway.validate_task(value, "step-1", "inspect")

    def test_rejects_oversized_context(self):
        value = dict(self.valid, context="x" * 3001)
        with self.assertRaises(gateway.ApiError):
            gateway.validate_task(value, "step-1", "inspect")

    def test_rejects_unknown_risk_level(self):
        value = dict(self.valid, risk_level="unrestricted")
        with self.assertRaises(gateway.ApiError):
            gateway.validate_task(value, "step-1", "inspect")

    def test_audit_design_task_has_deterministic_acceptance_criteria(self):
        step = {
            "id": "step-03",
            "kind": "design",
            "description": (
                "Design a bounded, volatile, append-only audit trail data "
                "structure residing in RAM. Ensure no physical disk writes occur."
            ),
        }
        task = gateway.model_task(step, {"architecture": "x86_64"})
        self.assertEqual(task["task_id"], "step-03")
        self.assertEqual(task["kind"], "design")
        self.assertEqual(task["execution_mode"], "proposal_only")
        self.assertGreaterEqual(len(task["acceptance_criteria"]), 1)
        self.assertLessEqual(len(task["acceptance_criteria"]), 8)
        self.assertIn("volatile", task["context"])
        self.assertIn("no disk I/O", task["context"])
        self.assertIn("indexed-read", task["acceptance_criteria"][1])

    def test_audit_source_task_is_deterministic_and_self_contained(self):
        step = {
            "id": "step-3",
            "kind": "write_source_proposal",
            "description": (
                "Implement RAM-only audit trail with 64 records, append-only "
                "semantics, complete audit.h and audit.c files."
            ),
            "inputs": {"proposal_only": True, "physical_disk_writes": False},
        }
        task = gateway.model_task(step, {"architecture": "x86_64"})
        self.assertEqual(task["task_id"], "step-3")
        self.assertEqual(task["kind"], "write_source_proposal")
        self.assertIn("64 records", task["context"])
        self.assertIn("complete files", task["context"])
        self.assertIn("lost on reboot", task["context"])
        self.assertEqual(task["execution_mode"], "proposal_only")
        self.assertEqual(task["required_inputs"], [])



    def test_deterministic_audit_proposal_compiles_and_obeys_bounds(self):
        import shutil
        import subprocess
        import tempfile

        proposal = gateway.deterministic_audit_source_proposal()
        self.assertEqual(
            {item["path"] for item in proposal["files"]},
            {"os/agent/audit.h", "os/agent/audit.c"},
        )
        self.assertEqual(proposal["jobs"], [])
        self.assertTrue(all(len(item["content"].encode("utf-8")) < 8192
                            for item in proposal["files"]))
        compiler = shutil.which("cc")
        self.assertIsNotNone(compiler)
        harness = r"""#include "audit.h"
#include <stdint.h>
int main(void) {
    struct audit_record record;
    const uint8_t payload[3] = {1u, 2u, 3u};
    uint32_t index;
    audit_reset();
    if (audit_count() != 0u) return 1;
    if (audit_append(100u, AUDIT_EVENT_SOURCE_FINDING, "task-1", "tcp.h:L6",
                     AUDIT_STATUS_SUCCESS, 0, payload, 3u) != AUDIT_OK) return 2;
    if (audit_count() != 1u) return 3;
    if (audit_read(0u, &record) != AUDIT_OK) return 4;
    if (record.sequence != 1u || record.timestamp != 100u ||
        record.content_length != 3u || record.content_hash == 0u ||
        record.content[2] != 3u) return 5;
    if (audit_append(101u, AUDIT_EVENT_TASK_OUTCOME, "task-1", "completed",
                     AUDIT_STATUS_SUCCESS, 0, 0, 0u) != AUDIT_OK) return 6;
    if (audit_read(1u, &record) != AUDIT_OK ||
        record.event_type != AUDIT_EVENT_TASK_OUTCOME) return 7;
    if (audit_read(2u, &record) != AUDIT_ERROR_RANGE) return 8;
    if (audit_append(102u, AUDIT_EVENT_TASK_IDENTITY, 0, "bad",
                     AUDIT_STATUS_PENDING, 0, 0, 0u) != AUDIT_ERROR_INVALID) return 9;
    if (audit_count() != 2u) return 10;
    for (index = 2u; index < AUDIT_MAX_RECORDS; ++index) {
        if (audit_append(100u + index, AUDIT_EVENT_TEST_OUTCOME, "task",
                         "test", AUDIT_STATUS_SUCCESS, 0, 0, 0u) != AUDIT_OK) return 9;
    }
    if (audit_count() != AUDIT_MAX_RECORDS) return 10;
    if (audit_append(999u, AUDIT_EVENT_TEST_OUTCOME, "overflow", "test",
                     AUDIT_STATUS_SUCCESS, 0, 0, 0u) != AUDIT_ERROR_FULL) return 11;
    if (audit_read(0u, &record) != AUDIT_OK || record.sequence != 1u) return 12;
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            for item in proposal["files"]:
                (root / pathlib.Path(item["path"]).name).write_text(
                    item["content"], encoding="utf-8"
                )
            (root / "audit_test.c").write_text(harness, encoding="utf-8")
            executable = root / "audit_test"
            subprocess.run(
                [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(root), str(root / "audit_test.c"),
                 str(root / "audit.c"), "-o", str(executable)],
                check=True, capture_output=True, text=True,
            )
            subprocess.run([str(executable)], check=True, capture_output=True, text=True)


if __name__ == "__main__":
    unittest.main()
