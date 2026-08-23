#include "TimeSeriesStats.hpp"
#include <cassert>
#include <cmath>
#include <iostream>
using namespace inventorymanager;
using namespace inventorymanager::timeseries;

int main() {
    std::mt19937_64 rng(1234);
    ARMAModel arma({0.5}, {0.2}, 10.0, 1.0);
    for (int t=0;t<100;++t) assert(std::isfinite(arma.Next(t,rng)));
    auto arma_forecast = arma.Perturbed(0.1, PerturbationMode::Relative);
    assert(std::isfinite(arma_forecast->Next(0,rng)));

    GARCHModel garch(0.0, 0.1, {0.1}, {0.8});
    EGARCHModel egarch(0.0, -0.1, 0.15, 0.9, -0.1);
    StochasticVolatilityModel sv(0.0, -1.0, 0.95, 0.2);
    for(int t=0;t<100;++t){assert(std::isfinite(garch.Next(t,rng)));assert(std::isfinite(egarch.Next(t,rng)));assert(std::isfinite(sv.Next(t,rng)));}

    PeriodicARModel par({{0.2},{0.8}}, {5.0,10.0}, {1.0,1.0});
    ThresholdARModel tar(5.0,{0.2},{0.7},2.0,8.0,1.0);
    for(int t=0;t<20;++t){assert(std::isfinite(par.Next(t,rng)));assert(std::isfinite(tar.Next(t,rng)));}

    MarkovSwitchingARModel ms({{2.0,{0.2},1.0},{10.0,{0.6},2.0}}, {{0.9,0.1},{0.2,0.8}});
    ARFIMAModel arfima({0.2},0.2,{0.1},0.0,1.0,64);
    for(int t=0;t<100;++t){assert(std::isfinite(ms.Next(t,rng)));assert(std::isfinite(arfima.Next(t,rng)));}

    INAR1Model inar(0.5,std::make_shared<PoissonDistribution>(2.0));
    INGARCH11Model ingarch(1.0,0.2,0.5);
    for(int t=0;t<100;++t){(void)inar.Next(1,t,rng);(void)ingarch.Next(1,t,rng);}

    RealToCountModel demand(20.0,false);
    demand.SetModel(1,std::make_unique<ARMAModel>(std::vector<double>{0.4},std::vector<double>{},0.0,1.0));
    for(int t=0;t<20;++t) (void)demand.Next(1,t,rng);
    auto perturbed=demand.Perturbed(0.05,PerturbationMode::Relative);
    (void)perturbed->Next(1,0,rng);

    NegativeBinomialDistribution nb(3.0,0.4);
    auto pmf=nb.ForecastPmf(20); double sum=0; for(double p:pmf)sum+=p; assert(std::abs(sum-1.0)<1e-9);
    std::cout << "Time-series simulation tests passed.\n";
}
