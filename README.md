# Open Supply Chain Simulator v1.0

A dependency-light C++17 framework for reproducible inventory and procurement simulation under stochastic demand, forecast error, supplier failure, lead-time uncertainty, and capacity constraints.

## v1.0 architecture

The public engine separates four concerns:

1. **Simulation** — demand processes, inventory state, suppliers, contracts, arrivals, and shortages.
2. **Procurement pipeline** — `InventoryTargetGenerator -> SupplierSelector -> OrderOptimizer`.
3. **Experiments** — named experiment classes executed by `ExperimentRunner`.
4. **Metrics** — reusable observers that turn step records into publication-ready outcomes.

![Architecture](images/architecture.svg)

## Build and test

```bash
make clean
make test
```

Build the configuration-driven executable:

```bash
make run_experiment
./run_experiment configs/basic.yaml results.csv
```

## Experiment API

```cpp
ExperimentRunner runner;
runner.Add(std::make_unique<SupplierFailureExperiment>(
    "supplier reliability",
    simulation_body,
    StandardMetrics(0.08)));

auto results = runner.RunAll();
```

Built-in experiment types:

- `InventoryPolicyComparisonExperiment`
- `ForecastPerturbationExperiment`
- `SupplierFailureExperiment`
- `CapacityExperiment`
- `LeadTimeExperiment`
- `BullwhipExperiment`

## Metrics

`HoldingCostMetric`, `ProcurementCostMetric`, `ServiceLevelMetric`, `FillRateMetric`, `InventoryTurnsMetric`, `BullwhipMetric`, `ForecastBiasMetric`, `ForecastRMSEMetric`, `WasteMetric`, and `StockoutMetric`.

`WasteMetric` consumes explicit `wasted_quantity` supplied by the scenario. This permits healthcare-specific expiry, cold-chain failure, damage, and disposal rules to remain scenario modules instead of being hard-coded into the inventory engine.

## Procurement pipeline

```cpp
manager.SetPolicy(std::make_unique<ProcurementPipelinePolicy>(
    std::make_unique<ForecastTargetGenerator>(safety_stock),
    std::make_unique<LowestCostSupplierSelector>(),
    std::make_unique<ContractAwareOrderOptimizer>()));
```

Target generation, supplier selection, and order normalization are now independently replaceable. Existing `BaseStockPolicy`, `ReorderPointPolicy`, and `ForecastAwareBaseStockPolicy` remain available for compatibility and benchmarking.

## Configuration

The included parser supports a documented dependency-free YAML subset: nested mappings, scalar values, comments, and inline lists. See [`configs/basic.yaml`](configs/basic.yaml). A full YAML implementation can be plugged in later without changing experiment APIs.

## Repository map

- `InventoryManager.hpp` — simulation state machine
- `Supplier.hpp` — supplier-item contract graph
- `TimeSeriesStats.hpp` — stochastic ground-truth models
- `ProcurementPolicy.hpp` — original benchmark policies
- `ProcurementPipeline.hpp` — decomposed procurement architecture
- `Metrics.hpp` — first-class metrics
- `Experiment.hpp` — experiment framework and runner
- `Config.hpp` — YAML-subset configuration loader
- `run_experiment.cpp` — command-line runner
- `docs/api/` — API documentation
- `benchmarks/` — benchmark notes and representative outputs

## Scope and extension boundary

The open framework is intended for reproducible scenario analysis. Forecast estimation, proprietary clinical-demand models, stochastic optimization, advanced allocation, and production integrations can implement the public interfaces without being included in this repository.

## License

MIT. See [LICENSE](LICENSE).
