# Experiment API

`Experiment` is the unit of executable research design. Its only required operation is `Run()`, which returns an `ExperimentResult` containing dimensions and metric values.

`MetricExperiment` implements the common lifecycle:

1. reset every metric;
2. execute a scenario body;
3. stream each `SimulationStepRecord` to every metric;
4. collect final metric values.

The six named classes intentionally carry semantic meaning while sharing the same safe implementation. New experiment families can either inherit from `MetricExperiment` or implement `Experiment` directly.

`ExperimentRunner::Add()` takes ownership through `std::unique_ptr`. `RunAll()` executes in insertion order and returns one result per experiment.
