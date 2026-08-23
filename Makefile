CXX ?= c++
CXXFLAGS ?= -std=c++17 -Wall -Wextra -Wpedantic -O2

.PHONY: all test run clean experiments

all: implementation_test timeseries_test experiment_framework_test run_experiment

implementation_test: implementation_test.cpp CostFunction.hpp InventoryManager.hpp ProcurementPolicy.hpp Supplier.hpp SupplyChainSimulator.hpp TimeSeriesStats.hpp Types.hpp
	$(CXX) $(CXXFLAGS) implementation_test.cpp -o implementation_test

timeseries_test: timeseries_test.cpp TimeSeriesStats.hpp Types.hpp
	$(CXX) $(CXXFLAGS) timeseries_test.cpp -o timeseries_test

experiment_framework_test: experiment_framework_test.cpp Experiment.hpp Metrics.hpp ProcurementPipeline.hpp Config.hpp
	$(CXX) $(CXXFLAGS) experiment_framework_test.cpp -o experiment_framework_test

run_experiment: run_experiment.cpp Experiment.hpp Metrics.hpp ProcurementPipeline.hpp Config.hpp
	$(CXX) $(CXXFLAGS) run_experiment.cpp -o run_experiment

test: all
	./implementation_test
	./timeseries_test
	./experiment_framework_test
	./run_experiment configs/basic.yaml /tmp/inventory_v1_results.csv

test_config:
	./run_experiment configs/basic.yaml results.csv

experiments: comprehensive_experiments.cpp
	$(CXX) $(CXXFLAGS) comprehensive_experiments.cpp -o comprehensive_experiments

run: test

clean:
	rm -f implementation_test timeseries_test experiment_framework_test run_experiment comprehensive_experiments test_config.yaml results.csv
