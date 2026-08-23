#include "Experiment.hpp"
#include "ProcurementPipeline.hpp"
#include "Config.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
using namespace inventorymanager;
using namespace inventorymanager::experiments;
int main(){
    ExperimentRunner runner;
    runner.Add(std::make_unique<CapacityExperiment>("capacity",[](){
        SimulationStepRecord r; r.step.procurement_cost=4.0;r.step.demand_results.push_back({Demand{1,10,0},8,2});r.inventory_after[1]=5;return std::vector<SimulationStepRecord>{r};
    },StandardMetrics(0.1)));
    auto results=runner.RunAll();assert(results.size()==1);assert(results[0].metrics.size()==10);
    std::ofstream y("test_config.yaml");y<<"experiment:\n  periods: 12\n  metrics: [fill_rate, stockout_units]\n";y.close();
    auto c=inventorymanager::config::Config::FromYamlFile("test_config.yaml");assert(c.GetInt("experiment.periods")==12);assert(c.GetList("experiment.metrics").size()==2);
    ProcurementContext ctx{{{1,0}},DemandForecast{},std::vector<Order>{},std::unordered_map<SupplierId,Supplier>{{1,{1,"s"}}},SupplierItemMap{},0};
    std::cout<<"Experiment framework tests passed.\n";
}
