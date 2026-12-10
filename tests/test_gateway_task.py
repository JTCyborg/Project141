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


if __name__ == "__main__":
    unittest.main()
