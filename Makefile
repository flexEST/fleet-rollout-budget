CXXFLAGS ?= -O2 -std=c++17 -Wall -Wextra -Wpedantic -Werror
.PHONY: test clean
fleet-rollout-budget: fleet.cpp
	$(CXX) $(CXXFLAGS) $< -o $@
test: fleet-rollout-budget
	python3 tests/test_cli.py
clean:
	rm -f fleet-rollout-budget
