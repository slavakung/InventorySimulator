# Supply-chain simulator refactor notes

This version keeps the integer-ID refactor and adds an explicit bipartite procurement graph:

```text
Item
  id
  name

Supplier
  id
  name

SupplierItem
  item_id
  supplier_id
  lead_time
  acceptance_probability
  cost_function
  minimum_order_quantity
  lot_size
  capacity_per_period
```

## Why this structure

`Item` is now just the SKU/master-data identity. `Supplier` is now just the supplier identity. Procurement terms live in `SupplierItem`, because lead time, reliability, order cost, MOQ, lot size, and capacity are properties of the relationship between one item and one supplier.

The manager owns:

- `ItemCatalog catalog_`
- `std::unordered_map<SupplierId, Supplier> suppliers_`
- `SupplierItemMap supplier_items_`

`Procure(item_id, quantity, supplier_id)` now selects a `SupplierItem` contract, normalizes the requested quantity against MOQ and lot size, checks capacity, samples acceptance probability, then schedules an order using the contract lead time.

## Compatibility notes

The public example code should now use:

```cpp
manager.AddSupplier(7, Supplier{7, "primary"});
manager.AddSupplierItem(widget, 7, 1, std::make_shared<LinearAffineCostQ>(1.0, 2.0));
```

rather than putting item terms inside `Supplier`.

## Distribution cleanup

The distribution interface uses `Sample()` for random draws and `ForecastPmf(max_k)` for analytical forecast vectors. This makes the distinction explicit: sampling uses C++ standard library distributions, while forecast buckets require a PMF representation.

## Validation

Validated with:

```bash
make clean && make test
g++ -std=c++17 -Wall -Wextra -Wpedantic -O2 test.cpp -o smoke_test && ./smoke_test
```
