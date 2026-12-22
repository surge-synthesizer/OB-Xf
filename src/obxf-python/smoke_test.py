"""Checks that a built obxfpy module loads, and that params and the MPE matrix round trip."""

import tempfile
from pathlib import Path

import obxfpy

engine = obxfpy.ObxfEngine(48000.0)

engine.set_param("FilterCutoff", 0.25)
assert abs(engine.get_param("FilterCutoff") - 0.25) < 1e-5

engine.set_mpe_modulation("Slide", 1, "FilterCutoff", 0.5)
assert engine.get_matrix() == [
    {"dimension": "Slide", "row": 1, "target": "FilterCutoff", "depth": 0.5}
]

with tempfile.TemporaryDirectory() as folder:
    patch = Path(folder) / "patch"
    engine.save_patch(str(patch))
    assert b'FilterCutoff="0.25' in patch.read_bytes()

engine.note_on(60, 100)
engine.process(512)

print("obxfpy smoke test passed")
