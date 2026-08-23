# Procurement pipeline API

`InventoryTargetGenerator` determines desired inventory positions. `SupplierSelector` chooses a supplier for each gap. `OrderOptimizer` converts the gap and supplier into a feasible `ProcurementDecision`.

Included implementations:

- fixed base-stock and forecast-based target generators;
- first-available, lowest-cost, and fastest supplier selectors;
- contract-aware order optimizer, enforcing MOQ, lot size, and capacity.

The manager remains responsible for sampling supplier acceptance, scheduling accepted orders, receiving arrivals, and charging procurement cost.
