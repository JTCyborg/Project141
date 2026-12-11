"""Global model statistics required by the upstream LiteLLM adapter."""
import threading
class GlobalModelStats:
    def __init__(self):
        self._cost = 0.0
        self._n_calls = 0
        self._lock = threading.Lock()
    def add(self, cost: float) -> None:
        with self._lock:
            self._cost += cost
            self._n_calls += 1
    @property
    def cost(self) -> float:
        return self._cost
    @property
    def n_calls(self) -> int:
        return self._n_calls
GLOBAL_MODEL_STATS = GlobalModelStats()
