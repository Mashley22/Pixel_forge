#!/usr/bin/env python3
"""Check that Catch2's JUnit report attributes Vulkan validation errors correctly."""

from __future__ import annotations

import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path


def main() -> int:
  binary = Path(sys.argv[1])
  with tempfile.TemporaryDirectory() as tmp:
    report = Path(tmp) / "junit.xml"
    run = subprocess.run(
      [str(binary), "--reporter", "junit", "--out", str(report)],
      capture_output=True,
      text=True,
      check=False,
    )
    suite = ET.parse(report).getroot().find("testsuite")
    if suite is None:
      raise AssertionError(f"no testsuite in {report.read_text()}")

    cases = suite.findall("testcase")
    failures = [
      (case.attrib["name"], failure)
      for case in cases
      for failure in case.findall("failure")
    ]
    expected_names = [
      case.attrib["name"]
      for case in cases
      if "unsuppressed validation error" in case.attrib["name"]
    ]
    if not failures and len(expected_names) == 1:
      deliberate = next(
          case for case in cases if case.attrib["name"] == expected_names[0])
      if deliberate.find("skipped") is not None:
        print("SKIPPED: Vulkan validation layer unavailable")
        return 0
    if len(expected_names) != 1:
      raise AssertionError(f"expected one deliberate-error test case, got {expected_names}")
    if run.returncode == 0:
      raise AssertionError("deliberate unsuppressed validation error did not fail the run")
    if [name for name, _ in failures] != expected_names:
      raise AssertionError(
        f"JUnit failures {[name for name, _ in failures]} != {expected_names}"
      )

    failure = failures[0][1]
    if failure.attrib.get("type") != "VulkanValidationError":
      raise AssertionError(f"unexpected failure type: {failure.attrib.get('type')}")
    if "VUID-" not in "".join(failure.itertext()):
      raise AssertionError(f"missing Vulkan validation message in {''.join(failure.itertext())}")
    if suite.attrib.get("failures") != str(len(failures)):
      raise AssertionError(
        f"testsuite failures={suite.attrib.get('failures')} != {len(failures)}"
      )
    if "Vulkan validation error (outside test case):" not in run.stderr:
      raise AssertionError("late validation error was not reported on stderr")

    print(f"OK: failure attributed to {expected_names[0]}; late error reported outside Catch2")
    return 0


if __name__ == "__main__":
  sys.exit(main())
