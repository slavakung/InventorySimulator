#include "InventoryManager.hpp"
#include "TimeSeriesStats.hpp"
#include "CostFunction.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>
using namespace inventorymanager;
using namespace inventorymanager::timeseries;

struct Spec { std::string name; int regime; double nominal_mean; std::function<std::unique_ptr<CountModel>()> make; };
static std::vector<double> coeffs(int p,double gain){std::vector<double> v(p); double s=0; for(int i=0;i<p;++i){v[i]=gain*std::pow(0.55,i);s+=std::abs(v[i]);} if(s>0.92)for(double&x:v)x*=0.92/s; return v;}
static std::vector<Spec> Specs(){
 std::vector<Spec> out;
 for(int r=0;r<10;++r){ double mean=4.0+2.0*r, gain=0.08+0.075*r; int p=1+r%5; double sd=0.5+0.25*r; size_t mem=16u<< (r%4);
  out.push_back({"iid_poisson",r,mean,[=]{auto m=std::make_unique<IndependentDistributionCountModel>();m->SetDistribution(1,std::make_shared<PoissonDistribution>(mean));return m;}});
  out.push_back({"iid_geometric",r,mean,[=]{auto m=std::make_unique<IndependentDistributionCountModel>();m->SetDistribution(1,std::make_shared<GeometricDistribution>(1.0/(mean+1.0)));return m;}});
  out.push_back({"iid_uniform",r,mean,[=]{auto m=std::make_unique<IndependentDistributionCountModel>();m->SetDistribution(1,std::make_shared<UniformIntDistribution>(0,(uint64_t)std::llround(2*mean)));return m;}});
  out.push_back({"iid_negative_binomial",r,mean,[=]{auto m=std::make_unique<IndependentDistributionCountModel>();m->SetDistribution(1,std::make_shared<NegativeBinomialDistribution>(2.0+0.5*r,(2.0+0.5*r)/(2.0+0.5*r+mean)));return m;}});
  out.push_back({"gaussian_white_noise",r,mean,[=]{auto m=std::make_unique<RealToCountModel>(mean,false);m->SetModel(1,std::make_unique<GaussianWhiteNoiseModel>(0,sd));return m;}});
  out.push_back({"arma",r,mean,[=]{auto m=std::make_unique<RealToCountModel>(mean,false);m->SetModel(1,std::make_unique<ARMAModel>(coeffs(p,gain),std::vector<double>(r%3,0.08+0.02*r),0,sd));return m;}});
  out.push_back({"arima",r,mean,[=]{auto m=std::make_unique<RealToCountModel>(mean,false);m->SetModel(1,std::make_unique<ARIMAModel>(coeffs(p,std::min(gain,.55)),1,std::vector<double>{0.1},0,sd));return m;}});
  out.push_back({"arfima",r,mean,[=]{auto m=std::make_unique<RealToCountModel>(mean,false);m->SetModel(1,std::make_unique<ARFIMAModel>(coeffs(p,std::min(gain,.45)),-.35+.075*r,std::vector<double>{0.08},0,sd,mem));return m;}});
  out.push_back({"periodic_ar",r,mean,[=]{std::vector<std::vector<double>> a(4);for(int s=0;s<4;++s)a[s]=coeffs(p,std::min(.75,gain*(.7+.2*s)));auto m=std::make_unique<RealToCountModel>(mean,false);m->SetModel(1,std::make_unique<PeriodicARModel>(a,std::vector<double>{-1,0,1,2},std::vector<double>(4,sd)));return m;}});
  out.push_back({"garch",r,mean,[=]{auto m=std::make_unique<RealToCountModel>(mean,false);m->SetModel(1,std::make_unique<GARCHModel>(0,0.05+0.03*r,std::vector<double>{0.05+0.025*r},std::vector<double>{std::min(.9,.55+.03*r)}));return m;}});
  out.push_back({"egarch",r,mean,[=]{auto m=std::make_unique<RealToCountModel>(mean,false);m->SetModel(1,std::make_unique<EGARCHModel>(0,-1+.08*r,.08+.02*r,std::min(.97,.65+.03*r),-.12));return m;}});
  out.push_back({"stochastic_volatility",r,mean,[=]{auto m=std::make_unique<RealToCountModel>(mean,false);m->SetModel(1,std::make_unique<StochasticVolatilityModel>(0,-1+.08*r,std::min(.98,.65+.03*r),.08+.025*r));return m;}});
  out.push_back({"threshold_ar",r,mean,[=]{auto m=std::make_unique<RealToCountModel>(mean,false);m->SetModel(1,std::make_unique<ThresholdARModel>(0,coeffs(p,std::min(.35,gain)),coeffs(p,std::min(.8,gain+.25)),-1,2,sd));return m;}});
  out.push_back({"markov_switching_ar",r,mean,[=]{using R=MarkovSwitchingARModel::Regime;auto m=std::make_unique<RealToCountModel>(mean,false);m->SetModel(1,std::make_unique<MarkovSwitchingARModel>(std::vector<R>{{-2,coeffs(p,.2),sd},{3,coeffs(p,std::min(.75,gain+.2)),sd*1.5}},std::vector<std::vector<double>>{{.92-.02*(r%3),.08+.02*(r%3)},{.15,.85}}));return m;}});
  out.push_back({"inar1",r,mean,[=]{return std::make_unique<INAR1Model>(std::min(.9,gain),std::make_shared<PoissonDistribution>(mean*(1-std::min(.9,gain))));}});
  out.push_back({"ingarch11",r,mean,[=]{double a=std::min(.45,.08+.025*r),b=std::min(.45,.12+.025*r);return std::make_unique<INGARCH11Model>(mean*(1-a-b),a,b);}});
 }
 return out;
}
static DemandDistribution point(uint64_t x){x=std::min<uint64_t>(x,128); DemandDistribution d(static_cast<size_t>(x)+1,0); d.back()=1; return d;}
struct Metrics{double cost=0,proc=0;uint64_t unsat=0,excess=0,over_periods=0;};
static Metrics Run(const std::vector<uint64_t>& demand,const std::vector<uint64_t>& forecast,const std::string& policy,uint64_t seed,double mean){
 constexpr int H=5, LEAD=2; constexpr uint64_t CAP=50; std::mt19937_64 rng(seed); std::bernoulli_distribution accept(.85);
 uint64_t inv=(uint64_t)std::ceil(mean*2); std::vector<uint64_t> arrivals(demand.size()+LEAD+1,0); Metrics m;
 for(size_t t=0;t<demand.size();++t){inv+=arrivals[t]; uint64_t fulfilled=std::min(inv,demand[t]); inv-=fulfilled; uint64_t uns=demand[t]-fulfilled; m.unsat+=uns; m.cost+=8.0*uns;
   uint64_t on_order=0; for(size_t k=t+1;k<std::min(arrivals.size(),t+LEAD+1);++k)on_order+=arrivals[k]; uint64_t pos=inv+on_order, qty=0;
   if(policy=="base_stock"){uint64_t target=(uint64_t)std::ceil(mean*4);if(pos<target)qty=target-pos;}
   else if(policy=="reorder_point"){uint64_t rp=(uint64_t)std::ceil(mean*2),target=(uint64_t)std::ceil(mean*4);if(pos<=rp&&pos<target)qty=target-pos;}
   else {uint64_t expected=0;for(int h=0;h<H;++h)expected+=forecast[std::min(forecast.size()-1,t+h)];uint64_t target=expected+(uint64_t)std::ceil(mean);if(pos<target)qty=target-pos;}
   qty=std::min<uint64_t>(qty,100); if(qty&&accept(rng)){arrivals[t+LEAD]+=qty;m.proc+=2.0+qty;}
   m.cost+=.08*inv;if(inv>CAP){m.excess+=inv-CAP;m.over_periods++;m.cost+=.5*(inv-CAP);} }
 m.cost+=m.proc; return m;
}
int main(int argc,char**argv){int reps=100,periods=60,start=0,count=1000000;if(argc>1)reps=std::stoi(argv[1]);if(argc>2)periods=std::stoi(argv[2]);if(argc>3)start=std::stoi(argv[3]);if(argc>4)count=std::stoi(argv[4]);std::string outname=argc>5?argv[5]:"experiment_results.csv";std::ofstream f(outname);f<<"model,regime,policy,perturb_mode,perturb_level,replicate,total_cost,procurement_cost,unsatisfied_orders,stock_excess_units,periods_over_capacity\n";
 std::vector<std::pair<std::string,double>> perturb={{"none",0},{"absolute",-0.10},{"absolute",-0.05},{"absolute",0.05},{"absolute",0.10},{"absolute",0.20},{"relative",-0.2},{"relative",-0.1},{"relative",0.1},{"relative",0.2},{"relative",0.4}};
 auto all=Specs(); int end=std::min<int>((int)all.size(),start+count); std::vector<Spec> specs(all.begin()+start,all.begin()+end); size_t done=0; for(auto&sp:specs){for(int rep=0;rep<reps;++rep){uint64_t seed=0x9e3779b97f4a7c15ULL ^ ((uint64_t)sp.regime<<40) ^ ((uint64_t)rep<<8) ^ std::hash<std::string>{}(sp.name);auto truth=sp.make();std::mt19937_64 rt(seed);std::vector<uint64_t>d(periods);for(int t=0;t<periods;++t)d[t]=std::min<uint64_t>(128,truth->Next(1,t,rt));std::vector<uint64_t> same(periods+5);for(size_t t=0;t<same.size();++t)same[t]=t<d.size()?d[t]:d.back();for(auto pol:{std::string("base_stock"),std::string("reorder_point")}){auto x=Run(d,same,pol,seed+17,sp.nominal_mean);f<<sp.name<<','<<sp.regime<<','<<pol<<",na,0,"<<rep<<','<<x.cost<<','<<x.proc<<','<<x.unsat<<','<<x.excess<<','<<x.over_periods<<'\n';}
 for(auto [mode,lev]:perturb){auto fm=sp.make();if(mode!="none")fm=fm->Perturbed(lev,mode=="absolute"?PerturbationMode::Absolute:PerturbationMode::Relative);std::mt19937_64 rf(seed);std::vector<uint64_t>pred(periods+5);for(size_t t=0;t<pred.size();++t)pred[t]=std::min<uint64_t>(128,fm->Next(1,(int)t,rf));auto x=Run(d,pred,"forecast_aware",seed+31,sp.nominal_mean);f<<sp.name<<','<<sp.regime<<",forecast_aware,"<<mode<<','<<lev<<','<<rep<<','<<x.cost<<','<<x.proc<<','<<x.unsat<<','<<x.excess<<','<<x.over_periods<<'\n';}
 } if(++done%10==0)std::cerr<<"completed "<<done<<"/"<<specs.size()<<" model-regimes\n";} std::cout<<"Wrote experiment_results.csv with "<<specs.size()*reps*13<<" rows\n";}
