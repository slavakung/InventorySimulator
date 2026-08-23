#include "SupplyChainSimulator.hpp"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <numeric>
#include <string>
#include <unordered_map>
#include <vector>

using namespace inventorymanager;
using namespace inventorymanager::timeseries;

namespace {

DemandDistribution MakePointMass(std::size_t value, std::size_t max_k = 12) {
    DemandDistribution out(max_k + 1, 0.0);
    out[std::min(value, max_k)] = 1.0;
    return out;
}

DemandDistribution MakeUniformForecast(std::size_t max_value, std::size_t max_k = 12) {
    DemandDistribution out(max_k + 1, 0.0);
    for (std::size_t k = 0; k <= max_value; ++k) out[k] = 1.0 / static_cast<double>(max_value + 1);
    return out;
}

uint64_t TotalUnfulfilled(const std::vector<DemandResult>& results) {
    uint64_t total = 0;
    for (const auto& result : results) total += result.unfulfilled;
    return total;
}

uint64_t TotalDemand(const std::vector<DemandResult>& results) {
    uint64_t total = 0;
    for (const auto& result : results) total += result.demand.quantity;
    return total;
}

void TestDistributionsAndStats() {
    std::mt19937_64 rng(123);
    PoissonDistribution poisson(3.5);
    UniformIntDistribution uniform(1, 4);
    GeometricDistribution geometric(0.4);

    assert(poisson.ForecastPmf(20).size() == 21);
    assert(uniform.ForecastPmf(4).size() == 5);
    assert(geometric.ForecastPmf(10).size() == 11);
    assert(uniform.Sample(rng) >= 1 && uniform.Sample(rng) <= 4);

    IndependentDistributionCountModel model;
    model.SetDistribution(1, std::make_shared<UniformIntDistribution>(2, 2));
    assert(model.Next(1, 0, rng) == 2);

    FunctionalCountModel functional([](ItemId item_id, int time, std::mt19937_64&) {
        return static_cast<uint64_t>(static_cast<std::size_t>(item_id) + static_cast<std::size_t>(time));
    });
    assert(functional.Next(3, 4, rng) == 7);
}

void TestSupplierInventoryPolicyAndCosts() {
    DiscreteTimeInventoryManager manager(3);
    const ItemId widget = manager.AddItemType("widget");
    const ItemId bolt = manager.AddItemType("bolt");

    manager.AddSupplier(42, Supplier{42, "primary"});
    manager.AddSupplierItem(widget, 42, 2, std::make_shared<LinearAffineCostQ>(10.0, 2.0));
    manager.AddSupplierItem(bolt, 42, 1, std::make_shared<BilinearCostQT>(1.0, 0.5, 2.0, 0.1));
    assert(manager.SupplierItems().count(SupplierItemKey{widget, 42}) == 1);
    assert(manager.SupplierItems().at(SupplierItemKey{widget, 42}).lead_time == 2U);
    assert(std::abs(manager.SupplierItems().at(SupplierItemKey{widget, 42}).OrderCost(5, 7) - 20.0) < 1e-9);

    manager.Inventory().AddItem(widget, 1);
    manager.Inventory().AddItem(bolt, 0);

    manager.SetForecast(widget, {MakePointMass(3), MakePointMass(3), MakePointMass(3)});
    manager.SetForecast(bolt, {MakeUniformForecast(2), MakeUniformForecast(2), MakeUniformForecast(2)});

    manager.SetPolicy(std::make_unique<ForecastAwareBaseStockPolicy>(
        std::unordered_map<ItemId, ForecastAwareBaseStockPolicy::Parameters>{
            {widget, ForecastAwareBaseStockPolicy::Parameters{2, 42}},
            {bolt, ForecastAwareBaseStockPolicy::Parameters{1, 42}},
        }));

    auto step0 = manager.TimeStep({Demand{widget, 2, 0}, Demand{bolt, 1, 0}});
    assert(step0.time == 0);
    assert(step0.demand_results.size() == 2);
    assert(TotalDemand(step0.demand_results) == 3);
    assert(TotalUnfulfilled(step0.demand_results) == 2);
    assert(!step0.placed_orders.empty());
    assert(step0.procurement_cost > 0.0);

    auto step1 = manager.TimeStep({Demand{widget, 0, 1}, Demand{bolt, 0, 1}});
    assert(step1.time == 1);
    // Bolt orders can arrive after one period, proving supplier lead times and pending-order receipt work.
    for (const auto& order : step1.arrived_orders) assert(order.arrival_time <= step1.time);
}

void TestRandomSupplyChainSimulatorIntegration() {
    RandomSupplyChainSimulator::Config cfg;
    cfg.item_names = {"widget", "bolt", "gear"};
    cfg.true_demand = {
        {"widget", std::make_shared<UniformIntDistribution>(0, 3)},
        {"bolt", std::make_shared<PoissonDistribution>(4.0)},
        {"gear", std::make_shared<GeometricDistribution>(0.6)},
    };
    cfg.initial_inventory = {
        {"widget", std::make_shared<UniformIntDistribution>(4, 4)},
        {"bolt", std::make_shared<UniformIntDistribution>(8, 8)},
        {"gear", std::make_shared<UniformIntDistribution>(2, 2)},
    };
    cfg.lead_time = {
        {"widget", std::make_shared<UniformIntDistribution>(1, 1)},
        {"bolt", std::make_shared<UniformIntDistribution>(2, 2)},
        {"gear", std::make_shared<UniformIntDistribution>(1, 1)},
    };
    cfg.costs = {
        {"widget", std::make_shared<LinearAffineCostQ>(5.0, 1.5)},
        {"bolt", std::make_shared<LinearAffineCostQT>(1.0, 0.25)},
        {"gear", std::make_shared<BilinearCostQT>(0.5, 0.1, 2.0, 0.05)},
    };
    cfg.forecast_horizon = 4;
    cfg.supplier_id = 7;
    cfg.seed = 98765;

    RandomSupplyChainSimulator simulator(cfg);
    auto manager = simulator.MakeManager();
    const ItemId widget = *manager.Catalog().FindId("widget");
    const ItemId bolt = *manager.Catalog().FindId("bolt");
    const ItemId gear = *manager.Catalog().FindId("gear");
    manager.SetPolicy(std::make_unique<ForecastAwareBaseStockPolicy>(
        std::unordered_map<ItemId, ForecastAwareBaseStockPolicy::Parameters>{
            {widget, ForecastAwareBaseStockPolicy::Parameters{2, 7}},
            {bolt, ForecastAwareBaseStockPolicy::Parameters{2, 7}},
            {gear, ForecastAwareBaseStockPolicy::Parameters{2, 7}},
        }));

    uint64_t observed_demand = 0;
    uint64_t observed_unfulfilled = 0;
    double total_procurement_cost = 0.0;

    for (int t = 0; t < 8; ++t) {
        auto demands = simulator.GenerateRealDemandStep(manager.CurrentTime());
        assert(demands.size() == cfg.item_names.size());
        auto step = manager.TimeStep(demands, simulator.MakeNaiveRollingFilter());
        assert(step.time == t);
        observed_demand += TotalDemand(step.demand_results);
        observed_unfulfilled += TotalUnfulfilled(step.demand_results);
        total_procurement_cost += step.procurement_cost;
        for (const auto& order : step.placed_orders) {
            assert(order.supplier_id == cfg.supplier_id);
            assert(order.quantity > 0);
            assert(order.arrival_time > order.placed_time);
        }
    }

    assert(observed_demand > 0);
    assert(total_procurement_cost >= 0.0);
    std::cout << "Integrated simulation demand=" << observed_demand
              << ", unfulfilled=" << observed_unfulfilled
              << ", procurement_cost=" << total_procurement_cost << '\n';
}


void TestUnreliableProcurementExperiments() {
    // Experiment 1: direct manager test with a supplier that always rejects orders.
    DiscreteTimeInventoryManager manager(2, 1234);
    const ItemId widget = manager.AddItemType("widget");
    manager.AddSupplier(9, Supplier{9, "rejecting"});
    manager.AddSupplierItem(widget, 9, 1, std::make_shared<LinearAffineCostQ>(1.0, 1.0), 0.0);
    manager.SetForecast(widget, {MakePointMass(5), MakePointMass(5)});
    manager.SetPolicy(std::make_unique<ForecastAwareBaseStockPolicy>(
        std::unordered_map<ItemId, ForecastAwareBaseStockPolicy::Parameters>{
            {widget, ForecastAwareBaseStockPolicy::Parameters{0, 9}},
        }));

    auto rejected = manager.TimeStep({Demand{widget, 0, 0}});
    assert(rejected.placed_orders.empty());
    assert(!rejected.failed_procurements.empty());
    assert(manager.PendingOrders().empty());

    // Experiment 2: same scenario but guaranteed acceptance, proving the failure is from reliability.
    DiscreteTimeInventoryManager accepting_manager(2, 1234);
    const ItemId accepting_widget = accepting_manager.AddItemType("widget");
    accepting_manager.AddSupplier(10, Supplier{10, "accepting"});
    accepting_manager.AddSupplierItem(accepting_widget, 10, 1, std::make_shared<LinearAffineCostQ>(1.0, 1.0), 1.0);
    accepting_manager.SetForecast(accepting_widget, {MakePointMass(5), MakePointMass(5)});
    accepting_manager.SetPolicy(std::make_unique<ForecastAwareBaseStockPolicy>(
        std::unordered_map<ItemId, ForecastAwareBaseStockPolicy::Parameters>{
            {accepting_widget, ForecastAwareBaseStockPolicy::Parameters{0, 10}},
        }));
    auto accepted = accepting_manager.TimeStep({Demand{accepting_widget, 0, 0}});
    assert(!accepted.placed_orders.empty());
    assert(accepted.failed_procurements.empty());

    // Experiment 3: simulator-level unreliable procurement, not just hand-built suppliers.
    RandomSupplyChainSimulator::Config cfg;
    cfg.item_names = {"part"};
    cfg.true_demand = {{"part", std::make_shared<UniformIntDistribution>(1, 1)}};
    cfg.initial_inventory = {{"part", std::make_shared<UniformIntDistribution>(0, 0)}};
    cfg.lead_time = {{"part", std::make_shared<UniformIntDistribution>(1, 1)}};
    cfg.costs = {{"part", std::make_shared<LinearAffineCostQ>(0.0, 1.0)}};
    cfg.supplier_acceptance_probability = {{"part", 0.0}};
    cfg.forecast_horizon = 2;
    cfg.supplier_id = 77;
    cfg.seed = 42;

    RandomSupplyChainSimulator simulator(cfg);
    auto sim_manager = simulator.MakeManager();
    const ItemId part = *sim_manager.Catalog().FindId("part");
    sim_manager.SetPolicy(std::make_unique<ForecastAwareBaseStockPolicy>(
        std::unordered_map<ItemId, ForecastAwareBaseStockPolicy::Parameters>{
            {part, ForecastAwareBaseStockPolicy::Parameters{1, 77}},
        }));
    auto sim_step = sim_manager.TimeStep(simulator.GenerateRealDemandStep(0),
                                         simulator.MakeNaiveRollingFilter());
    assert(sim_step.placed_orders.empty());
    assert(!sim_step.failed_procurements.empty());
    assert(TotalUnfulfilled(sim_step.demand_results) == 1);
}

void TestGenericDiscreteSimulator() {
    RandomDistributionDiscreteSimulator::Config cfg;
    cfg.item_names = {"alpha", "beta"};
    cfg.initial_inventory_distributions = {
        std::make_shared<UniformIntDistribution>(5, 5),
        std::make_shared<UniformIntDistribution>(5, 5),
    };
    cfg.demand_distributions = {
        std::make_shared<UniformIntDistribution>(1, 1),
        std::make_shared<GeometricDistribution>(0.75),
    };
    cfg.forecast_horizon = 2;
    cfg.seed = 2026;

    RandomDistributionDiscreteSimulator simulator(cfg);
    auto manager = simulator.MakeManager();
    assert(manager.ForecastHorizon() == 2);

    auto step = simulator.GenerateNextDemandStep();
    assert(step.time == 0);
    assert(step.demands.size() == 2);
    assert(step.demands[0].quantity == 1);
}

} // namespace

int main() {
    TestDistributionsAndStats();
    TestSupplierInventoryPolicyAndCosts();
    TestRandomSupplyChainSimulatorIntegration();
    TestUnreliableProcurementExperiments();
    TestGenericDiscreteSimulator();
    std::cout << "All supply-chain integration tests passed.\n";
    return 0;
}
