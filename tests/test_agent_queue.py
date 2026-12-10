import pathlib
import shutil
import subprocess
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
AGENT_C = ROOT / "os" / "agent" / "agent.c"
AGENT_H = ROOT / "os" / "agent" / "agent.h"


HARNESS = r"""
#include "agent.h"
#include <assert.h>
#include <stdint.h>

int main(void) {
    uint32_t index = 99;
    const struct agent_plan_step *step = 0;

    agent_plan_reset();
    assert(agent_plan_count() == 0);
    assert(agent_plan_finalize() == 0);
    assert(agent_plan_add("step-1", "inspect", "Inspect source tree"));
    assert(!agent_plan_add("step-1", "design", "Duplicate identifier"));
    assert(!agent_plan_add("step-2", "shell", "Must be rejected"));
    assert(agent_plan_add("step-2", "design", "Design bounded task"));
    assert(agent_plan_count() == 2);
    assert(agent_plan_finalize());
    assert(!agent_plan_add("step-3", "test", "Cannot append after finalize"));

    assert(agent_plan_claim_next(&index, &step) == 1);
    assert(index == 0);
    assert(step != 0 && step->state == AGENT_STEP_CLAIMED);
    assert(agent_plan_count_state(AGENT_STEP_CLAIMED) == 1);

    /* A second task cannot be claimed while the first is outstanding. */
    assert(agent_plan_claim_next(&index, &step) == 0);
    assert(agent_plan_complete(0, 0));
    assert(agent_plan_count_state(AGENT_STEP_FAILED) == 1);
    assert(agent_plan_retry(0));
    assert(agent_plan_claim_next(&index, &step) == 1);
    assert(index == 0);
    assert(agent_plan_complete(index, 1));
    assert(agent_plan_claim_next(&index, &step) == 1);
    assert(index == 1);
    assert(agent_plan_release(index));
    assert(agent_plan_claim_next(&index, &step) == 1);
    assert(index == 1);
    assert(agent_plan_complete(index, 1));
    assert(agent_plan_claim_next(&index, &step) == 0);
    assert(agent_plan_count_state(AGENT_STEP_SUCCEEDED) == 2);

    agent_plan_reset();
    assert(agent_plan_add("build-1", "build", "Build kernel"));
    assert(agent_plan_add("review-1", "review", "Review result"));
    assert(agent_plan_finalize());
    assert(agent_plan_claim_next(&index, &step) == 1);
    assert(agent_plan_block(index));
    assert(agent_plan_count_state(AGENT_STEP_BLOCKED) == 1);
    assert(agent_plan_claim_next(&index, &step) == 1);
    assert(index == 1);
    assert(agent_plan_complete(index, 1));
    assert(agent_plan_count_state(AGENT_STEP_SUCCEEDED) == 1);
    assert(agent_plan_count_state(AGENT_STEP_BLOCKED) == 1);
    assert(agent_plan_claim_next(&index, &step) == 0);

    agent_plan_reset();
    for (uint32_t i = 0; i < AGENT_PLAN_MAX_STEPS; ++i) {
        char id[16];
        id[0] = 's'; id[1] = '0' + (char)i; id[2] = 0;
        assert(agent_plan_add(id, "test", "Capacity test"));
    }
    assert(!agent_plan_add("overflow", "test", "Must overflow"));
    assert(agent_plan_count() == AGENT_PLAN_MAX_STEPS);
    assert(agent_plan_finalize());
    return 0;
}
"""


class NativeAgentQueueTests(unittest.TestCase):
    def test_queue_state_machine_and_validation(self):
        compiler = shutil.which("cc") or shutil.which("clang")
        if compiler is None:
            self.skipTest("C compiler is not installed")
        with tempfile.TemporaryDirectory(prefix="project141-agent-test-") as temp:
            temp_path = pathlib.Path(temp)
            harness = temp_path / "agent_queue_test.c"
            binary = temp_path / "agent_queue_test"
            harness.write_text(HARNESS, encoding="utf-8")
            subprocess.run(
                [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                 "-I", str(AGENT_H.parent), str(harness), str(AGENT_C),
                 "-o", str(binary)],
                check=True, capture_output=True, text=True, timeout=30,
            )
            subprocess.run([str(binary)], check=True, timeout=10)


if __name__ == "__main__":
    unittest.main()
