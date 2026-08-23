# Comprehensive supply-chain experiments

The experiment runner covers all 16 implemented demand-model families across 10 parameter regimes. Regime index increases nominal demand, dynamic gain/feedback, innovation scale, lag order (1–5), and—where relevant—long-memory truncation, persistence, transition probabilities, or dispersion.

For every model/regime combination:

- `BaseStockPolicy` and `ReorderPointPolicy` are each run for 100 replications.
- `ForecastAwareBaseStockPolicy` is run for 100 replications with an unperturbed forecast and ten misspecified forecasts:
  - absolute: -0.10, -0.05, +0.05, +0.10, +0.20
  - relative: -20%, -10%, +10%, +20%, +40%
- Each replication runs for 30 periods with a five-period forecast horizon.
- Procurement has a two-period lead time, 85% acceptance probability, 100-unit order capacity, and affine cost `2 + quantity`.

## Metrics

Total cost is:

`procurement cost + 0.08 * end-of-period inventory + 8 * unfulfilled units + 0.5 * units above inventory capacity`.

Inventory capacity is 50 units. `stock_excess_units` is the cumulative quantity above 50 across periods, while `periods_over_capacity` counts periods with an overflow.

The detailed CSV contains 208,000 simulation rows (16 models × 10 regimes × 13 policy/forecast scenarios × 100 replications). `experiment_summary.csv` provides grouped means, standard deviations, medians, and 5th/95th percentiles.

The runner uses aligned random seeds for ground truth and perturbed forecasts, so parameter perturbation is not confounded unnecessarily by unrelated random-number streams. Demand and forecast values are capped at 128 to keep explosive/nonstationary regimes numerically bounded for inventory experiments.
