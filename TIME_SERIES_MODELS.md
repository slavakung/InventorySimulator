# Time-series simulation models

`TimeSeriesStats.hpp` now separates continuous-valued stochastic processes (`RealTimeSeriesModel`) from non-negative count demand models (`CountModel`). All built-in parametric models support:

```cpp
model.Perturbed(0.10, PerturbationMode::Relative); // every parameter moves by 10%
model.Perturbed(0.25, PerturbationMode::Absolute); // add 0.25 to every parameter
```

Probability and positivity constraints are enforced after perturbation. Stateful simulations expose `Reset()` and keep mutable histories internally so they remain compatible with the existing const `Next(...)` interface.

Implemented ground-truth families:

- Independent Poisson, geometric, uniform-integer, and negative-binomial counts
- Gaussian white noise
- ARMA and integrated ARIMA
- finite-truncation ARFIMA for long memory
- periodic autoregression (PAR)
- GARCH and EGARCH conditional volatility
- stochastic volatility
- threshold / SETAR-style autoregression
- Markov-switching autoregression
- INAR(1) count processes
- Poisson INGARCH(1,1) count processes
- real-valued-to-count adapter with identity or exponential link

The finite ARFIMA truncation is intentional: exact infinite-memory simulation is impossible in finite storage. The caller controls the approximation using the `truncation` constructor parameter.

## Ground truth versus forecast model

```cpp
auto truth = std::make_unique<ARMAModel>(
    std::vector<double>{0.6},
    std::vector<double>{0.2},
    20.0,
    2.0);

auto forecast = truth->Perturbed(0.10, PerturbationMode::Relative);
```

The two instances have independent state. This allows the forecast data-generating assumption to be a controlled misspecification of the ground-truth process.
