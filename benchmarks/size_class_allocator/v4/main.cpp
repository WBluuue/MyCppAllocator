#include "accounting.hpp"
using namespace experiment;
int main(int argc,char** argv)
try
{
    cout<<std::setprecision(15);
    if(argc==2 && string(argv[1])=="validate"){validate();return 0;}
    check(argc==8,"action mode workload n api order argument");
    string action=argv[1];
    Case c{argv[2],argv[3],argv[5],argv[6],std::stoul(argv[4])};
    auto arg=std::stoull(argv[7]);
    if(c.mode=="Timer")
    {
        vector<u64> times(arg);
        for(auto& t:times)t=latency([]{});
        samples(times);cout<<"samples="<<arg<<" split=0\n";
    }
    else if(action=="trace")replay(c);
    else if(controlled(c))event_study(c,action,arg);
    else if(c.api=="Direct"){Direct a;standard(c,a,action,arg);}
    else {PMR a;standard(c,static_cast<Resource&>(a),action,arg);}
    return 0;
}
catch(const std::exception& e)
{
    std::cerr<<e.what()<<'\n';return 1;
}
