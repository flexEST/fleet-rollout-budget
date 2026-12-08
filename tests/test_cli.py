import collections
import pathlib
import random
import subprocess
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
BIN = ROOT / "fleet-rollout-budget"


def run(data):
    return subprocess.run([BIN, "-"], input=data, text=True, capture_output=True)


class PlannerTest(unittest.TestCase):
    def test_demo(self):
        demo = (ROOT / "examples/retail.tsv").read_text()
        result = run(demo)
        self.assertEqual(result.returncode, 1)
        self.assertIn("blocked\t-\teast-a\tsite:east,domain:radio", result.stdout)
        self.assertIn("scheduled\t2\tsouth-a", result.stdout)
        self.assertIn("scheduled=5,blocked=1,waves=2,over_budget=0", result.stdout)
        self.assertEqual(result.stdout, run(demo).stdout)

    def test_order_and_capacity(self):
        result = run("parallel\t1\nsite\ts\t8\ndomain\td\t8\n"
                     "device\tb\ts\td\tpending\t2\ndevice\ta\ts\td\tpending\t2\n"
                     "device\tc\ts\td\tpending\t9\n")
        self.assertEqual(result.returncode, 0)
        self.assertEqual([line.split("\t")[:3] for line in result.stdout.splitlines()[1:4]],
                         [["scheduled", "1", "c"], ["scheduled", "2", "a"],
                          ["scheduled", "3", "b"]])

    def test_existing_overage(self):
        result = run("parallel\t3\nsite\ts\t0\ndomain\td\t1\ndevice\ta\ts\td\toffline\t0\n")
        self.assertIn("over_budget\tsite\ts\t1/0 offline", result.stdout)
        self.assertNotIn("scheduled\t", result.stdout)
        self.assertEqual(result.returncode, 1)

    def test_disjoint_scope_still_rolls(self):
        result = run("parallel\t2\nsite\ts\t0\nsite\tx\t1\ndomain\td\t1\ndomain\ty\t1\n"
                     "device\ta\ts\td\toffline\t0\ndevice\tb\tx\ty\tpending\t1\n")
        self.assertIn("scheduled\t1\tb", result.stdout)
        self.assertEqual(result.returncode, 1)

    def test_bad_inputs_never_print_partial_plan(self):
        prefix = "parallel\t1\nsite\ts\t1\ndomain\td\t1\n"
        for data, needle in [
            ("", "missing parallel"),
            ("parallel\t0\n", "positive"),
            (prefix + "site\ts\t2\n", "duplicate site"),
            (prefix + "device\tx\ts\te\tpending\t0\n", "unknown domain"),
            (prefix + "device\tx\tt\td\tpending\t0\n", "unknown site"),
            (prefix + "device\tx\ts\td\tunknown\t0\n", "expected pending"),
            (prefix + "device\tx\ts\td\tpending\t-2\n", "expected integer"),
            (prefix + "device\tx\ts\td\tpending\t0\n" * 2, "duplicate device"),
            (prefix + "device\tx\ts\td\tpending\n", "wrong field count"),
            (prefix + "bad\tvalue\n", "unknown record"),
        ]:
            with self.subTest(data=data):
                result = run(data)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, "")
                self.assertIn(needle, result.stderr)

    def test_crlf_and_no_final_newline(self):
        result = run("# comment\r\nparallel\t2\r\nsite\ts\t1\r\ndomain\td\t1\r\n"
                     "device\tx\ts\td\tpending\t0")
        self.assertEqual(result.returncode, 0)
        self.assertIn("scheduled\t1\tx", result.stdout)

    def test_generated_plans_respect_independent_budget_checker(self):
        rng = random.Random(1553)
        for scenario in range(80):
            with self.subTest(scenario=scenario):
                parallel = rng.randint(1, 5)
                sites = {f"s{i}": rng.randint(0, 5) for i in range(3)}
                domains = {f"d{i}": rng.randint(0, 5) for i in range(3)}
                lines = [f"parallel\t{parallel}"]
                lines += [f"site\t{s}\t{n}" for s, n in sites.items()]
                lines += [f"domain\t{d}\t{n}" for d, n in domains.items()]
                devices = {}
                for i in range(rng.randint(2, 45)):
                    site = rng.choice(list(sites))
                    domain = rng.choice(list(domains))
                    state = rng.choice(["pending"] * 8 + ["offline", "healthy"])
                    devices[str(i)] = site, domain, state
                    lines.append(f"device\t{i}\t{site}\t{domain}\t{state}\t{i % 4}")
                result = run("\n".join(lines))
                self.assertIn(result.returncode, (0, 1), result.stderr)
                baseline = collections.Counter(lo for s, d, state in devices.values()
                                               if state == "offline" for lo in (s, d))
                by_wave = collections.defaultdict(list)
                seen = set()
                for line in result.stdout.splitlines()[1:-1]:
                    kind, wave, ident, _ = line.split("\t")
                    if kind == "over_budget":
                        continue
                    self.assertNotIn(ident, seen)
                    seen.add(ident)
                    site, domain, state = devices[ident]
                    self.assertEqual(state, "pending")
                    if kind == "blocked":
                        self.assertTrue(baseline[site] >= sites[site] or
                                        baseline[domain] >= domains[domain])
                    else:
                        self.assertEqual(kind, "scheduled")
                        by_wave[int(wave)].append((site, domain))
                self.assertEqual(seen, {i for i, d in devices.items() if d[2] == "pending"})
                for entries in by_wave.values():
                    self.assertLessEqual(len(entries), parallel)
                    counts = collections.Counter(loc for s, d in entries for loc in (s, d))
                    for loc, count in counts.items():
                        cap = sites[loc] if loc in sites else domains[loc]
                        self.assertLessEqual(count + baseline[loc], cap)


if __name__ == "__main__":
    unittest.main()
