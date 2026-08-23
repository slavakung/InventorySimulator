#include "Config.hpp"
#include "Experiment.hpp"
#include "ProcurementPipeline.hpp"
#include "TimeSeriesStats.hpp"

#include <fstream>
#include <iostream>

using namespace inventorymanager;
using namespace inventorymanager::experiments;
using namespace inventorymanager::timeseries;

static std::vector<std::unique_ptr<Metric>> MetricsFromConfig(const config::Config& cfg) {
    std::vector<std::unique_ptr<Metric>> out;
    const auto names = cfg.GetList("experiment.metrics");
    for (const auto& name : names) {
        if (name=="holding_cost") out.push_back(std::make_unique<HoldingCostMetric>(cfg.GetDouble("costs.holding_per_unit_period",0.08)));
        else if (name=="procurement_cost") out.push_back(std::make_unique<ProcurementCostMetric>());
        else if (name=="service_level") out.push_back(std::make_unique<ServiceLevelMetric>());
        else if (name=="fill_rate") out.push_back(std::make_unique<FillRateMetric>());
        else if (name=="inventory_turns") out.push_back(std::make_unique<InventoryTurnsMetric>());
        else if (name=="bullwhip_ratio") out.push_back(std::make_unique<BullwhipMetric>());
        else if (name=="forecast_bias") out.push_back(std::make_unique<ForecastBiasMetric>());
        else if (name=="forecast_rmse") out.push_back(std::make_unique<ForecastRMSEMetric>());
        else if (name=="waste_units") out.push_back(std::make_unique<WasteMetric>());
        else if (name=="stockout_units") out.push_back(std::make_unique<StockoutMetric>());
        else throw std::invalid_argument("unknown metric: "+name);
    }
    return out.empty() ? StandardMetrics(cfg.GetDouble("costs.holding_per_unit_period",0.08)) : std::move(out);
}

static ExperimentBody MakeBody(const config::Config& cfg) {
    const int periods=cfg.GetInt("experiment.periods",30);
    const int replications=cfg.GetInt("experiment.replications",100);
    const uint64_t seed=cfg.GetUInt64("experiment.seed",42);
    const double lambda=cfg.GetDouble("simulator.demand.poisson_lambda",5.0);
    const int horizon=cfg.GetInt("simulator.forecast_horizon",5);
    const Quantity initial=cfg.GetUInt64("simulator.initial_inventory",10);
    const Quantity capacity=cfg.GetUInt64("simulator.inventory_capacity",50);
    const SupplierId supplier=static_cast<SupplierId>(cfg.GetInt("supplier.id",1));
    const uint32_t lead=static_cast<uint32_t>(cfg.GetInt("supplier.lead_time",2));
    const double acceptance=cfg.GetDouble("supplier.acceptance_probability",0.9);
    const std::string policy=cfg.GetString("policy.type","forecast_pipeline");
    return [=]() {
        std::vector<SimulationStepRecord> records;
        records.reserve(static_cast<size_t>(periods)*replications);
        for(int rep=0;rep<replications;++rep){
            std::mt19937_64 demand_rng(seed+static_cast<uint64_t>(rep)*7919ULL);
            PoissonDistribution demand_dist(lambda);
            DiscreteTimeInventoryManager manager(horizon,seed+rep);
            ItemId item=manager.AddItemType("item"); manager.Inventory().AddItem(item,initial);
            manager.AddSupplier(supplier,Supplier{supplier,"configured-supplier"});
            manager.AddSupplierItem(item,supplier,lead,std::make_shared<LinearAffineCostQ>(cfg.GetDouble("supplier.fixed_cost",1.0),cfg.GetDouble("supplier.unit_cost",1.0)),acceptance,1,1,cfg.GetUInt64("supplier.capacity_per_period",1000));
            std::vector<DemandDistribution> forecast(static_cast<size_t>(horizon),demand_dist.ForecastPmf(cfg.GetInt("simulator.forecast_max_k",30)));
            manager.SetForecast(item,forecast);
            if(policy=="base_stock") manager.SetPolicy(std::make_unique<BaseStockPolicy>(std::unordered_map<ItemId,Quantity>{{item,cfg.GetUInt64("policy.base_stock",20)}}));
            else if(policy=="reorder_point") manager.SetPolicy(std::make_unique<ReorderPointPolicy>(std::unordered_map<ItemId,ReorderPointPolicy::Parameters>{{item,{cfg.GetUInt64("policy.reorder_point",8),cfg.GetUInt64("policy.order_up_to",20),supplier}}}));
            else manager.SetPolicy(std::make_unique<ProcurementPipelinePolicy>(
                std::make_unique<ForecastTargetGenerator>(std::unordered_map<ItemId,Quantity>{{item,cfg.GetUInt64("policy.safety_stock",3)}}),
                cfg.GetString("policy.supplier_selector","lowest_cost")=="fastest" ? std::unique_ptr<SupplierSelector>(std::make_unique<FastestSupplierSelector>()) : std::unique_ptr<SupplierSelector>(std::make_unique<LowestCostSupplierSelector>()),
                std::make_unique<ContractAwareOrderOptimizer>()));
            for(int t=0;t<periods;++t){
                SimulationStepRecord r; r.time=t; r.inventory_before=manager.Inventory().Data();r.forecast_before=manager.Forecast();r.inventory_capacity[item]=capacity;
                Demand d{item,demand_dist.Sample(demand_rng),t}; r.step=manager.TimeStep({d});r.inventory_after=manager.Inventory().Data();
                const Quantity q=manager.Inventory().GetQuantity(item); if(q>capacity) r.wasted_quantity=q-capacity;
                records.push_back(std::move(r));
            }
        }
        return records;
    };
}

int main(int argc,char**argv){
    try{
        if(argc<2){std::cerr<<"usage: run_experiment <config.yaml> [results.csv]\n";return 2;}
        auto cfg=config::Config::FromYamlFile(argv[1]);
        auto body=MakeBody(cfg); auto metrics=MetricsFromConfig(cfg);
        std::string type=cfg.GetString("experiment.type","inventory_policy_comparison");
        std::unique_ptr<Experiment> experiment;
        const std::string name=cfg.GetString("experiment.name",type);
        if(type=="forecast_perturbation") experiment=std::make_unique<ForecastPerturbationExperiment>(name,body,std::move(metrics));
        else if(type=="supplier_failure") experiment=std::make_unique<SupplierFailureExperiment>(name,body,std::move(metrics));
        else if(type=="capacity") experiment=std::make_unique<CapacityExperiment>(name,body,std::move(metrics));
        else if(type=="lead_time") experiment=std::make_unique<LeadTimeExperiment>(name,body,std::move(metrics));
        else if(type=="bullwhip") experiment=std::make_unique<BullwhipExperiment>(name,body,std::move(metrics));
        else experiment=std::make_unique<InventoryPolicyComparisonExperiment>(name,body,std::move(metrics));
        ExperimentRunner runner;runner.Add(std::move(experiment));auto results=runner.RunAll();
        std::ostream* out=&std::cout;std::ofstream file;if(argc>=3){file.open(argv[2]);if(!file)throw std::runtime_error("cannot open output");out=&file;}
        *out<<"experiment,metric,value,unit\n";for(auto&r:results)for(auto&m:r.metrics)*out<<r.experiment_name<<','<<m.name<<','<<m.value<<','<<m.unit<<'\n';
        return 0;
    }catch(const std::exception&e){std::cerr<<"error: "<<e.what()<<'\n';return 1;}
}
