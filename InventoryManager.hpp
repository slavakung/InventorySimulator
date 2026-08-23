#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ProcurementPolicy.hpp"
#include "Supplier.hpp"
#include "Types.hpp"

namespace inventorymanager {

class InventoryState {
public:
    using Map = std::unordered_map<ItemId, Quantity>;

private:
    Map inv_state_;

public:
    [[nodiscard]] Quantity GetQuantity(ItemId item_id) const {
        auto it = inv_state_.find(item_id);
        return it == inv_state_.end() ? 0 : it->second;
    }

    [[nodiscard]] bool Contains(ItemId item_id) const { return inv_state_.find(item_id) != inv_state_.end(); }
    [[nodiscard]] const Map& Data() const { return inv_state_; }

    void AddItemType(ItemId item_id) {
        if (item_id == 0) throw std::invalid_argument("item_id must be nonzero");
        inv_state_.try_emplace(item_id, 0);
    }

    void AddItem(ItemId item_id, Quantity count = 1) {
        if (item_id == 0) throw std::invalid_argument("item_id must be nonzero");
        auto& current = inv_state_[item_id];
        if (std::numeric_limits<Quantity>::max() - current < count) {
            throw std::overflow_error("inventory quantity overflow");
        }
        current += count;
    }

    bool RemoveItem(ItemId item_id, Quantity count = 1) {
        auto it = inv_state_.find(item_id);
        if (it == inv_state_.end() || it->second < count) return false;
        it->second -= count;
        return true;
    }

    bool ChangeInventory(const InventoryChange& delta) {
        auto it = inv_state_.find(delta.item_id);
        if (it == inv_state_.end()) return false;
        if (delta.change < 0) {
            if (delta.change == std::numeric_limits<int64_t>::min()) return false;
            const auto amount = static_cast<Quantity>(-delta.change);
            if (it->second < amount) return false;
            it->second -= amount;
        } else {
            const auto amount = static_cast<Quantity>(delta.change);
            if (std::numeric_limits<Quantity>::max() - it->second < amount) return false;
            it->second += amount;
        }
        return true;
    }

    bool ChangeInventoryAtomic(const std::vector<InventoryChange>& deltas) {
        InventoryState copy = *this;
        for (const auto& delta : deltas) if (!copy.ChangeInventory(delta)) return false;
        *this = std::move(copy);
        return true;
    }
};

class DiscreteTimeInventoryManager {
public:
    using ForecastFilter = std::function<DemandDistribution(
        ItemId item_id,
        const std::vector<DemandDistribution>& old_item_forecast,
        const std::vector<DemandResult>& realized_demand_for_item,
        int current_time)>;

    struct StepResult {
        int time = 0;
        std::vector<Order> arrived_orders;
        std::vector<DemandResult> demand_results;
        std::vector<Order> placed_orders;
        std::vector<ProcurementDecision> failed_procurements;
        double procurement_cost = 0.0;
    };

private:
    int current_time_ = 0;
    int forecast_horizon_ = 0;
    ItemCatalog catalog_;
    InventoryState inventory_;
    std::unordered_map<SupplierId, Supplier> suppliers_;
    SupplierItemMap supplier_items_;
    std::vector<Order> pending_orders_;
    DemandForecast demand_forecast_;
    std::unique_ptr<ProcurementPolicy> policy_;
    std::mt19937_64 rng_;

public:
    explicit DiscreteTimeInventoryManager(int forecast_horizon, std::optional<uint64_t> seed = std::nullopt)
        : forecast_horizon_(forecast_horizon), rng_(MakeSeed(seed)) {
        if (forecast_horizon <= 0) throw std::invalid_argument("forecast_horizon must be positive");
    }

    [[nodiscard]] int CurrentTime() const { return current_time_; }
    [[nodiscard]] int ForecastHorizon() const { return forecast_horizon_; }
    [[nodiscard]] ItemCatalog& Catalog() { return catalog_; }
    [[nodiscard]] const ItemCatalog& Catalog() const { return catalog_; }
    [[nodiscard]] InventoryState& Inventory() { return inventory_; }
    [[nodiscard]] const InventoryState& Inventory() const { return inventory_; }
    [[nodiscard]] const std::vector<Order>& PendingOrders() const { return pending_orders_; }
    [[nodiscard]] const DemandForecast& Forecast() const { return demand_forecast_; }
    [[nodiscard]] const std::unordered_map<SupplierId, Supplier>& Suppliers() const { return suppliers_; }
    [[nodiscard]] const SupplierItemMap& SupplierItems() const { return supplier_items_; }

    [[nodiscard]] ItemId AddItemType(const std::string& name) {
        const ItemId id = catalog_.Register(name);
        inventory_.AddItemType(id);
        return id;
    }

    void AddItemType(ItemId item_id) { inventory_.AddItemType(item_id); }
    void AddSupplier(SupplierId id, Supplier supplier = Supplier{}) {
        if (id == 0) throw std::invalid_argument("supplier id must be nonzero");
        supplier.id = id;
        if (supplier.name.empty()) supplier.name = "supplier-" + std::to_string(id);
        suppliers_[id] = std::move(supplier);
    }

    void AddSupplierItem(SupplierItem contract) {
        ValidateSupplierItem(contract);
        if (suppliers_.find(contract.supplier_id) == suppliers_.end()) AddSupplier(contract.supplier_id);
        supplier_items_[SupplierItemKey{contract.item_id, contract.supplier_id}] = std::move(contract);
    }

    void AddSupplierItem(ItemId item_id, SupplierId supplier_id, uint32_t lead_time,
                         std::shared_ptr<const CostF> cost = nullptr,
                         double acceptance_probability = 1.0,
                         Quantity minimum_order_quantity = 1,
                         Quantity lot_size = 1,
                         Quantity capacity_per_period = std::numeric_limits<Quantity>::max()) {
        AddSupplierItem(SupplierItem{item_id, supplier_id, lead_time, acceptance_probability,
                                     std::move(cost), minimum_order_quantity, lot_size,
                                     capacity_per_period});
    }

    void SetPolicy(std::unique_ptr<ProcurementPolicy> policy) {
        if (!policy) throw std::invalid_argument("policy must not be null");
        policy_ = std::move(policy);
    }

    void SetForecast(ItemId item_id, std::vector<DemandDistribution> forecast) {
        if (static_cast<int>(forecast.size()) != forecast_horizon_) {
            throw std::invalid_argument("forecast length must equal forecast_horizon");
        }
        for (const auto& dist : forecast) ValidateDistribution(dist);
        demand_forecast_[item_id] = std::move(forecast);
    }

    void SetForecast(const std::string& item_name, std::vector<DemandDistribution> forecast) {
        SetForecast(AddItemType(item_name), std::move(forecast));
    }

    [[nodiscard]] bool Procure(ItemId item_id, Quantity quantity,
                               std::optional<SupplierId> supplier_id = std::nullopt) {
        if (quantity == 0) return false;
        auto selected = SelectSupplierItem(item_id, supplier_id);
        if (!selected) return false;
        const SupplierItem& contract = selected->get();
        auto actual_quantity = contract.NormalizeQuantity(quantity);
        if (!actual_quantity) return false;
        if (!contract.AcceptsOrder(rng_)) return false;
        if (contract.lead_time > static_cast<uint32_t>(std::numeric_limits<int>::max() - current_time_)) {
            throw std::overflow_error("order arrival time overflow");
        }
        pending_orders_.push_back(Order{item_id, *actual_quantity, current_time_,
                                        current_time_ + static_cast<int>(contract.lead_time), contract.supplier_id});
        return true;
    }

    [[nodiscard]] DemandResult HeedDemand(const Demand& demand) {
        inventory_.AddItemType(demand.item_id);
        const Quantity available = inventory_.GetQuantity(demand.item_id);
        const Quantity fulfilled = std::min(available, demand.quantity);
        const Quantity unfulfilled = demand.quantity - fulfilled;
        if (fulfilled > 0) inventory_.RemoveItem(demand.item_id, fulfilled);
        return DemandResult{demand, fulfilled, unfulfilled};
    }

    [[nodiscard]] StepResult TimeStep(const std::vector<Demand>& real_demands,
                                      const ForecastFilter& filter = nullptr) {
        StepResult result;
        result.time = current_time_;
        result.arrived_orders = ReceiveDueOrders();
        for (const auto& demand : real_demands) result.demand_results.push_back(HeedDemand(demand));
        UpdateForecasts(result.demand_results, filter);
        if (policy_) {
            auto orders = policy_->Decide(MakePolicyContext());
            for (const auto& decision : orders) {
                if (Procure(decision.item_id, decision.quantity, decision.supplier_id)) {
                    const Order& placed = pending_orders_.back();
                    result.placed_orders.push_back(placed);
                    result.procurement_cost += supplier_items_.at(SupplierItemKey{placed.item_id, placed.supplier_id})
                        .OrderCost(placed.quantity, current_time_);
                } else {
                    result.failed_procurements.push_back(decision);
                }
            }
        }
        ++current_time_;
        return result;
    }

private:
    static uint64_t MakeSeed(const std::optional<uint64_t>& seed) {
        if (seed) return *seed;
        std::random_device rd;
        return (static_cast<uint64_t>(rd()) << 32U) ^ static_cast<uint64_t>(rd());
    }

    [[nodiscard]] ProcurementContext MakePolicyContext() const {
        return ProcurementContext{inventory_.Data(), demand_forecast_, pending_orders_, suppliers_, supplier_items_, current_time_};
    }

    [[nodiscard]] std::optional<std::reference_wrapper<const SupplierItem>> SelectSupplierItem(
        ItemId item_id, std::optional<SupplierId> requested_supplier) const {
        if (requested_supplier) {
            auto it = supplier_items_.find(SupplierItemKey{item_id, *requested_supplier});
            if (it == supplier_items_.end()) return std::nullopt;
            return std::cref(it->second);
        }
        for (const auto& [key, contract] : supplier_items_) {
            if (key.item_id == item_id && suppliers_.find(key.supplier_id) != suppliers_.end()) {
                return std::cref(contract);
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] std::vector<Order> ReceiveDueOrders() {
        std::vector<Order> arrived;
        std::vector<Order> still_pending;
        for (const auto& order : pending_orders_) {
            if (order.arrival_time <= current_time_) {
                inventory_.AddItem(order.item_id, order.quantity);
                arrived.push_back(order);
            } else {
                still_pending.push_back(order);
            }
        }
        pending_orders_ = std::move(still_pending);
        return arrived;
    }

    void UpdateForecasts(const std::vector<DemandResult>& realized, const ForecastFilter& filter) {
        for (auto& [item_id, forecast] : demand_forecast_) {
            if (forecast.empty()) throw std::logic_error("internal error: empty forecast");
            DemandDistribution new_final_bucket;
            if (filter) {
                std::vector<DemandResult> item_realized;
                for (const auto& result : realized) if (result.demand.item_id == item_id) item_realized.push_back(result);
                new_final_bucket = filter(item_id, forecast, item_realized, current_time_);
                ValidateDistribution(new_final_bucket);
            } else {
                new_final_bucket = forecast.back();
            }
            for (std::size_t i = 1; i < forecast.size(); ++i) forecast[i - 1] = std::move(forecast[i]);
            forecast.back() = std::move(new_final_bucket);
        }
    }


    static void ValidateSupplierItem(const SupplierItem& contract) {
        if (contract.item_id == 0) throw std::invalid_argument("supplier item contract item_id must be nonzero");
        if (contract.supplier_id == 0) throw std::invalid_argument("supplier item contract supplier_id must be nonzero");
        if (contract.acceptance_probability < 0.0 || contract.acceptance_probability > 1.0) {
            throw std::invalid_argument("acceptance_probability must be in [0, 1]");
        }
        if (contract.minimum_order_quantity == 0) {
            throw std::invalid_argument("minimum_order_quantity must be positive");
        }
        if (contract.lot_size == 0) throw std::invalid_argument("lot_size must be positive");
        if (contract.capacity_per_period == 0) throw std::invalid_argument("capacity_per_period must be positive");
    }

    static void ValidateDistribution(const DemandDistribution& dist) {
        if (dist.empty()) throw std::invalid_argument("demand distribution must not be empty");
        double sum = 0.0;
        for (double p : dist) {
            if (p < -1e-12 || p > 1.0 + 1e-12 || !std::isfinite(p)) {
                throw std::invalid_argument("invalid probability value");
            }
            sum += p;
        }
        if (std::abs(sum - 1.0) > 1e-6) throw std::invalid_argument("probabilities must sum to 1");
    }
};

} // namespace inventorymanager
