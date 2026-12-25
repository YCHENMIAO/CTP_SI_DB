#include "TraderSpi.hpp"
#include <csignal>
#include <filesystem>
#include <fstream>
#include <regex>
#include <thread>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
namespace fs=std::filesystem;
namespace {
volatile std::sig_atomic_t stopping=0;
volatile std::sig_atomic_t refresh=0;
void reload(int){ refresh=1; }
void stop(int) { stopping=1; }

td::Config load() {
    const char* file="config/account.local.txt";
    struct stat st{};
    if(lstat(file,&st) || !S_ISREG(st.st_mode) || st.st_uid!=geteuid() || (st.st_mode&077))
        throw std::runtime_error("Require private config/account.local.txt (600)");
    std::ifstream in(file);
    td::Config c;
    for(std::string s; std::getline(in,s);) {
        if(s.ends_with('\r')) s.pop_back();
        if(s.empty() || s.starts_with('#')) continue;
        auto i=s.find(',');
        if(!i || i==s.npos || !c.emplace(s.substr(0,i),s.substr(i+1)).second)
            throw std::runtime_error("Invalid or duplicate config entry");
    }
    std::smatch m;
    if(!in.eof() || !std::regex_match(c.at("TradeFront"),m,std::regex("tcp://[a-zA-Z0-9.-]+:([0-9]{1,5})"))
        || std::stoi(m[1].str())<1 || std::stoi(m[1].str())>65535)
        throw std::runtime_error("Invalid TradeFront");
    return c;
}
}
int main(int argc,char** argv) try {
    std::string mode=argc==2?argv[1]:"";
    if(mode!="--check-config" && mode!="--run" && mode!="--verify") {
        std::cerr<<"Use --check-config (offline) or --verify (60s read-only) or --run (read-only login)\n";
        return 2;
    }
    fs::current_path(fs::canonical("/proc/self/exe").parent_path().parent_path());
    auto config=load();
    td::Requests requests(config);
    auto settings=td::Settings::read();
    if(mode=="--check-config") {
        std::cout<<"TD config OK, offline, no login\n";
        return 0;
    }
    umask(0077);
    fs::create_directories("runtime/flow");
    // Keep the lock until process exit, including SDK shutdown.
    int fd=open("runtime/trader.lock",O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW,0600);
    if(fd<0 || flock(fd,LOCK_EX|LOCK_NB)) throw std::runtime_error("TD lock unavailable");
    std::signal(SIGHUP,reload);
    std::signal(SIGINT,stop);
    std::signal(SIGTERM,stop);
    auto* api=CThostFtdcTraderApi::CreateFtdcTraderApi("runtime/flow/");
    if(!api) throw std::runtime_error("Create trader API failed");
    td::TraderSpi spi(*api,requests,settings);
    api->RegisterSpi(&spi);
    api->RegisterFront(config.at("TradeFront").data());
    api->Init();
    bool verify=mode=="--verify";
    int rc=verify?2:0;
    auto end=td::Clock::now()+std::chrono::seconds(60);
    try {
        while(!stopping) {
            bool manual=refresh;
            if(manual) refresh=0;
            if(spi.poll(td::Clock::now(),manual)==td::State::Failed) {rc=1;break;}
            if(verify) {
                auto snap=spi.snapshot();
                if(snap && snap->ready()) {
                    std::cerr<<"TD verification passed: all five data sets ready"<<std::endl;
                    rc=0;
                    break;
                }
                if(td::Clock::now()>=end) {
                    std::cerr<<"TD verification incomplete: ";
                    if(!snap || !snap->online) std::cerr<<"offline";
                    else for(int i=0;i<5;++i)
                        if(snap->status[i].stale) std::cerr<<td::label(td::Job(i))<<" ";
                    std::cerr<<std::endl;
                    break;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    } catch(...) {rc=1;std::cerr<<"TD worker stopped after exception\n";}
    api->RegisterSpi(nullptr);
    api->Release();
    return rc;
} catch(const std::exception& e) {
    std::cerr<<"TD startup error: "<<e.what()<<std::endl;
    return 1;
}

