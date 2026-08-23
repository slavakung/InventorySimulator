# Metrics API

A metric implements `Name`, `Clone`, `Reset`, `Observe`, and `Result`.

`SimulationStepRecord` includes before/after inventory, the forecast available before the decision, the complete manager step result, capacity metadata, and explicit waste. This is enough for operational, forecast, and procurement metrics without coupling metrics to manager internals.

Definitions:

- **Service level**: share of periods with no unfulfilled demand.
- **Fill rate**: fulfilled units divided by demanded units.
- **Inventory turns**: fulfilled units divided by average end-of-period inventory over the simulated horizon.
- **Bullwhip ratio**: sample variance of ordered units divided by sample variance of demanded units.
- **Forecast bias**: mean one-step forecast minus realized demand.
- **Forecast RMSE**: root mean squared one-step forecast error.
