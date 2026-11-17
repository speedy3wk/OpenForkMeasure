import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[1] / "scripts" / "qml-report.sh"


class QmlReportTest(unittest.TestCase):
    def run_report(self, *, fail_aot=False, missing_stats=False):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            build = root / "build"
            binaries = root / "bin"
            cache = build / ".rcc" / "qmlcache"
            responses = build / "module" / ".rcc" / "qmllint"
            for path in (binaries, cache, responses):
                path.mkdir(parents=True)

            cmake = binaries / "cmake"
            cmake.write_text(
                "#!/bin/sh\n"
                "case \"$4\" in\n"
                "  all_qmllint) exit 0 ;;\n"
                "  all_aotstats)\n"
                "    echo \"$4\" >> \"$MOCK_TRACE\"\n"
                "    if [ \"$MOCK_AOT_FAIL\" = 1 ]; then\n"
                "      echo 'simulated AOT failure' >&2\n"
                "      exit 1\n"
                "    fi ;;\n"
                "  *) exit 2 ;;\n"
                "esac\n",
                encoding="utf-8",
            )
            lint = binaries / "qmllint"
            lint.write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
            for program in (cmake, lint):
                program.chmod(0o755)
            (responses / "module.rsp").write_text("/example/Current.qml\n", encoding="utf-8")

            def stats(results):
                return {"modules": [{
                    "moduleId": "Example(ExampleTarget)",
                    "moduleFiles": [{
                        "filePath": "/example/Current.qml",
                        "entries": [{"codegenResult": result} for result in results],
                    }],
                }]}

            current = stats([0, 2])
            (cache / "ExampleTarget_Current_qml.cpp.aotstats").write_text(
                json.dumps(current), encoding="utf-8"
            )
            (cache / "OldModule_Current_qml.cpp.aotstats").write_text(
                json.dumps(stats([0] * 100)), encoding="utf-8"
            )
            if not missing_stats:
                (cache / "all_aotstats.aotstats").write_text(json.dumps(current), encoding="utf-8")
            report = root / "report.md"
            trace = root / "commands"
            env = os.environ.copy()
            env.update({
                "OFM_BUILD_DIR": str(build),
                "PATH": str(binaries) + os.pathsep + env["PATH"],
                "MOCK_TRACE": str(trace),
                "MOCK_AOT_FAIL": "1" if fail_aot else "0",
            })
            result = subprocess.run(
                [env.get("QML_REPORT_BASH", "bash"), str(SCRIPT), str(report)],
                env=env, text=True, capture_output=True, check=False,
            )
            return result, report.read_text(encoding="utf-8"), trace.read_text() if trace.exists() else ""

    def test_only_active_qt_statistics_are_counted(self):
        result, report, trace = self.run_report()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("1 of 2 bindings and functions compiled to C++ (**50.0%**)", report)
        self.assertIn("Current.qml", report)
        self.assertNotIn("OldModule", report)
        self.assertIn("all_aotstats", trace)

    def test_aot_collection_failures_are_reported(self):
        for options, detail in (({"fail_aot": True}, "simulated AOT failure"),
                                ({"missing_stats": True}, "all_aotstats.aotstats")):
            with self.subTest(**options):
                result, report, _ = self.run_report(**options)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("AOT statistics could not be read", report)
                self.assertIn(detail, report)


if __name__ == "__main__":
    unittest.main()
