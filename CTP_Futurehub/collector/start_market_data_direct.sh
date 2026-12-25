#!/usr/bin/env bash
# 只影响本次期货采集及其子进程。不会更改 Windows、Clash 或系统路由。
set -euo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")"
unset http_proxy https_proxy all_proxy ftp_proxy socks_proxy HTTP_PROXY HTTPS_PROXY ALL_PROXY FTP_PROXY SOCKS_PROXY
export no_proxy='*' NO_PROXY='*'
front=$(awk -F, '$1=="MarketFront"{sub(/\r$/,"",$2);print $2;exit}' config/account.local.txt)
[[ $front =~ ^tcp://([a-zA-Z0-9.-]+):[0-9]+$ ]] || { echo 'MarketFront 配置无效' >&2; exit 2; }
host=${BASH_REMATCH[1]}
echo "期货行情直连环境  $front"
case "${1:---run}" in
 --run)
    exec ./start_market_data.sh
    ;;
 --check)
    ./run_futures.sh --check-config
    ip route get "$host" || true
    # 只验证 SDK 前置连接，不登录、不读取账号密码、不订阅、不写库。
    tmp=$(mktemp -d)
    trap 'rm -f -- "$tmp/probe"; rmdir "$tmp" 2>/dev/null || true' EXIT
    g++ -std=c++17 -I../vendor/ctp/include -x c++ - -x none "$PWD/../vendor/ctp/lib/thostmduserapi_se.so" -o "$tmp/probe" <<'CPP'
#include "ThostFtdcMdApi.h"
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
struct Probe final : CThostFtdcMdSpi {
    void OnFrontConnected() override {
        std::fprintf(stderr,"CTP 前置已连接（未登录）\n");
        std::_Exit(0);
    }
    void OnFrontDisconnected(int code) override {
        std::fprintf(stderr,"CTP 前置断开 %d (0x%x)\n",code,code);
        std::_Exit(1);
    }
};
int main(int argc,char** argv){
    Probe p;
    auto* api=CThostFtdcMdApi::CreateFtdcMdApi();
    if(!api)return 2;
    api->RegisterSpi(&p);
    api->RegisterFront(argv[1]);
    api->Init();
    sleep(8);
    std::fprintf(stderr,"CTP 前置连接超时\n");
    std::_Exit(3);
}
CPP
    (cd "$tmp"; timeout 12 ./probe "$front")
    ;;
 *) echo "用法  $0 [--check|--run]" >&2; exit 2 ;;
esac
