#include "SupplyChainSimulator.hpp"
#include "InventoryManager.hpp"
#include <iostream>

int main() {
    using namespace inventorymanager;
    using namespace inventorymanager::timeseries;
    RandomSupplyChainSimulator::Config cfg;
    cfg.item_names = {"widget", "bolt"};
    cfg.true_demand["widget"] = std::make_shared<UniformIntDistribution>(0, 3);
    cfg.true_demand["bolt"] = std::make_shared<PoissonDistribution>(4.0);
    cfg.seed = 42;
    RandomSupplyChainSimulator sim(cfg);
    auto manager = sim.MakeManager();
    const ItemId widget = *manager.Catalog().FindId("widget");
    const ItemId bolt = *manager.Catalog().FindId("bolt");
    manager.AddSupplier(7, Supplier{7, "primary"});
    manager.AddSupplierItem(widget, 7, 1, std::make_shared<LinearAffineCostQ>(1.0, 2.0));
    manager.AddSupplierItem(bolt, 7, 1, std::make_shared<LinearAffineCostQ>(1.0, 1.0));
    manager.SetPolicy(std::make_unique<ForecastAwareBaseStockPolicy>(
        std::unordered_map<ItemId, ForecastAwareBaseStockPolicy::Parameters>{{widget, {2, 7}}, {bolt, {1, 7}}}));
    auto demands = sim.GenerateRealDemandStep(manager.CurrentTime());
    auto result = manager.TimeStep(demands, sim.MakeNaiveRollingFilter());
    std::cout << result.time << " " << result.demand_results.size() << " " << result.placed_orders.size() << "\n";
}
