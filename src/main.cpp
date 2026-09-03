#include <vector>
#include <ThostFtdcTraderApi.h>
#include <ThostFtdcMdApi.h>
#include <ThostFtdcUserApiDataType.h>
#include <ThostFtdcUserApiStruct.h>
#include <iostream>
#include <fstream>
#include <mutex>
#include <map>
#include <cstring>
#include <ThostFtdcMdApi.h>
#include "mdspi.h"
#include "tdspi.h"
#include "DataBuffer.h"
#include "indicator.h"
#include "StrategyWorker.h"
#include "DDBConfig.h"
#include "DDBInitializer.h"
#include "DDBWriter.h"
#include "MarketDataViewService.h"
#include "MinuteBarService.h"
#include "InstrumentMetadata.h"
#include "VolumeProfileService.h"
#include "FootprintService.h"
#include "gui/GUI_APP.h"
#include <algorithm>
#include <deque>
#include <cstdio>
#include <string>

using namespace std;

// 渲染每个窗口

map<string, string> accountConfig_map;//保存账户信息的map
std::map<std::string, std::string> contracts_map;//保存合约信息的表
map<string, CThostFtdcInstrumentField> g_mapInstruments; //保存所订阅的合约信息
vector<pair<string, string>> g_vctIFSpreads; //做套利用到两个合约的名称
//char** ppInstrumentID; //保存需要订阅的合约

//string g_strLeg1 = "sc2608";
//string g_strLeg2 = "sc2610";

void ReadConfigMap(map<string, string>& accountmap);
void ReadContracts(map<std::string, std::string>& contractmap);

CThostFtdcTraderApi* pTDUserApi;
CThostFtdcMdApi* pMDUserApi;
//CThostFtdcTraderApi* pTDUserApi = nullptr;


char AUTHCODE[] = "0000000000000000";
char APPID[] = "simnow_client_test";
TThostFtdcBrokerIDType	BROKER_ID;
TThostFtdcInvestorIDType INVESTOR_ID;
TThostFtdcPasswordType	PASSWORD;

//const char *ppInstrumentID[]={"IF2412","IF2501"};
int iInstrumentID;
int iRequestID; // 请求编号
vector<string> g_vctIFCodes;

#ifndef PROJECT_SOURCE_DIR
#define PROJECT_SOURCE_DIR "."
#endif

static std::string ProjectPath(const char* relativePath)
{
	return std::string(PROJECT_SOURCE_DIR) + "/" + relativePath;
}

int main()
{
	cerr << "---------------------------------------------" << endl;
	cerr << "---------------------------------------------" << endl;
	cerr << "-------------CTP高频交易系统启动-------------" << endl;
	cerr << "---------------------------------------------" << endl;
	cerr << "---------------------------------------------" << endl;
	//-----------------1、读取账户信息和订阅的合约信息-------------------
	ReadConfigMap(accountConfig_map);
	ReadContracts(contracts_map);
	std::snprintf(BROKER_ID, sizeof(BROKER_ID), "%s", accountConfig_map["brokerId"].c_str());
	std::snprintf(INVESTOR_ID, sizeof(INVESTOR_ID), "%s", accountConfig_map["userId"].c_str());
	std::snprintf(PASSWORD, sizeof(PASSWORD), "%s", accountConfig_map["passwd"].c_str());
	std::snprintf(AUTHCODE, sizeof(AUTHCODE), "%s", accountConfig_map["authcode"].c_str());
	std::snprintf(APPID, sizeof(APPID), "%s", accountConfig_map["appid"].c_str());

	DDBConfig ddbConfig;
	std::string ddbConfigError;
	if (!LoadDDBConfig(accountConfig_map, ddbConfig, ddbConfigError))
	{
		cerr << "DolphinDB配置无效，旁路将降级: " << ddbConfigError << endl;
		ddbConfig = DDBConfig{};
	}
	DDBInitializer ddbInitializer(ddbConfig);
	const DDBInitResult ddbInit = ddbInitializer.initialize();
	if (!ddbInit.available)
		cerr << "DolphinDB旁路暂不可用，CTP继续启动: " << ddbInit.error << endl;

	std::size_t volatilityWindow = 10000;
	std::size_t strategyQueueCapacity = 65536;
	std::chrono::microseconds strategySpinBudget{50};
	try {
		if (accountConfig_map.count("volatilityWindow")) volatilityWindow = std::max<std::size_t>(2, std::stoull(accountConfig_map["volatilityWindow"]));
		if (accountConfig_map.count("strategyQueueCapacity")) strategyQueueCapacity = std::max<std::size_t>(2, std::stoull(accountConfig_map["strategyQueueCapacity"]));
		if (accountConfig_map.count("strategySpinMicros")) strategySpinBudget = std::chrono::microseconds(std::stoll(accountConfig_map["strategySpinMicros"]));
	} catch (const std::exception&) { cerr << "本地管线数值配置无效，使用安全默认值" << endl; volatilityWindow=10000;strategyQueueCapacity=65536;strategySpinBudget=std::chrono::microseconds(50); }
	CDataBuffer dataBuffer(std::max<std::size_t>(volatilityWindow + 1, 10000), strategyQueueCapacity, ddbConfig.queueCapacity);
	IndicatorEngine indicator(IndicatorConfig{volatilityWindow});
	StrategyWorker strategyWorker(dataBuffer, indicator);
	DDBWriter ddbWriter(ddbConfig, dataBuffer);
	MarketDataViewService marketDataView(ddbConfig, dataBuffer);
	MinuteBarService minuteBars(ddbConfig, marketDataView);
	InstrumentMetadataStore instrumentMetadata;
	VolumeProfileService volumeProfiles(ddbConfig, marketDataView,
	                                    instrumentMetadata);
	FootprintService footprints(ddbConfig, marketDataView, instrumentMetadata);
	strategyWorker.start();
	marketDataView.start();
	minuteBars.start();
	volumeProfiles.start();
	footprints.start();
	if (ddbInit.writerEnabled)
		ddbWriter.start();
	else
		cerr << "DolphinDB结构不兼容，已禁用Writer以避免错误写入" << endl;

	//-----------------2、创建行情Api和回调类实例------------------------
	//-----------------参考ctp函数手册中的行情/交易接口API---------------
	std::string marketFlowPath = ProjectPath("flow/marketflow/");
	std::string tradeFlowPath = ProjectPath("flow/tradeflow/");
	pMDUserApi = CThostFtdcMdApi::CreateFtdcMdApi(marketFlowPath.c_str());
	if (pMDUserApi == nullptr)
	{
		cerr << "创建行情API失败" << endl;
		return 1;
	}
	const char* ver_Md = CThostFtdcMdApi::GetApiVersion();
	printf("行情API版本：%s\n", ver_Md);
	MdSpi* pMDUserSpi = new MdSpi(pMDUserApi, dataBuffer, TickValidationConfig{}, PipelineConfig{strategySpinBudget});
	pMDUserApi->RegisterSpi(pMDUserSpi);

	//-----------------3、创建交易Api和回调类实例------------------------
	pTDUserApi = CThostFtdcTraderApi::CreateFtdcTraderApi(tradeFlowPath.c_str());
	if (pTDUserApi == nullptr)
	{
		cerr << "创建交易API失败" << endl;
		pMDUserApi->RegisterSpi(nullptr);
		pMDUserApi->Release();
		pMDUserApi = nullptr;
		delete pMDUserSpi;
		return 1;
	}
	TdSpi* pTDUserSpi = new TdSpi(instrumentMetadata);
	pTDUserApi->RegisterSpi(pTDUserSpi);//api注册回调类

	pTDUserApi->SubscribePublicTopic(THOST_TERT_RESTART);//订阅公有流
	pTDUserApi->SubscribePrivateTopic(THOST_TERT_QUICK);//订阅私有流

	GuiApp gui(dataBuffer, indicator, marketDataView, minuteBars, volumeProfiles, footprints);
	if (!gui.Initialize())
	{
		cerr << "GUI初始化失败，CTP未启动" << endl;
		pMDUserApi->RegisterSpi(nullptr);
		pTDUserApi->RegisterSpi(nullptr);
		pMDUserApi->Release();
		pTDUserApi->Release();
		pMDUserApi = nullptr;
		pTDUserApi = nullptr;
		delete pMDUserSpi;
		delete pTDUserSpi;
		strategyWorker.stop();
		ddbWriter.stop();
		return 1;
	}

	//--------------启动行情线程，行情线程引导交易线程-
	char mdFront[50];
	std::snprintf(mdFront, sizeof(mdFront), "%s", accountConfig_map["MarketFront"].c_str());
	pMDUserApi->RegisterFront(mdFront);
	pMDUserApi->Init();

	// CTP 使用内部线程处理回调，主线程运行 GLFW/ImGui 事件循环。
	gui.Run();
	// GUI 不再提交历史请求后，先停止独立的 DolphinDB 历史读取线程。
	volumeProfiles.stop();
	footprints.stop();
	minuteBars.stop();
	marketDataView.stop();

	// 主窗口关闭后先停止行情回调，避免行情回调继续启动或访问交易 API。
	if (pMDUserApi != nullptr)
	{
		pMDUserApi->RegisterSpi(nullptr);
		pMDUserApi->Release();
		pMDUserApi = nullptr;
	}
	if (pTDUserApi != nullptr)
	{
		pTDUserApi->RegisterSpi(nullptr);
		pTDUserApi->Release();
		pTDUserApi = nullptr;
	}
	strategyWorker.stop();
	ddbWriter.stop();
	dataBuffer.RequestStop();

	delete pMDUserSpi;
	delete pTDUserSpi;
	gui.Shutdown();
	return 0;
}


void ReadContracts(map<std::string, std::string>& contractmap)
{
	std::ifstream file2(ProjectPath("config/contracts.txt"), ios::in);
	string fieldKey;
	string fieldValue;
	char dataLine[512];
	if (!file2)
	{
		cout << "配置文件不存在" << endl;
		return;
	}
	else
	{
		while (file2.getline(dataLine, sizeof(dataLine), '\n'))
		{
			int length = strlen(dataLine);
			char tmp[128];
			for (int i = 0, j = 0, count = 0; i < length + 1; i++)
			{
				if (dataLine[i] != ',' && dataLine[i] != '\0')
					tmp[j++] = dataLine[i];
				else
				{

					tmp[j] = '\0';
					count++;
					j = 0;
					switch (count)
					{
					case 1:
						fieldKey = tmp;
						break;
					case 2:
						fieldValue = tmp;
					default:
						break;
					}
				}
			}
			contractmap.insert(make_pair(fieldKey, fieldValue));
		}
	}
	file2.close();
}

void ReadConfigMap(map<std::string, std::string>& accountmap)
{
	std::ifstream file1(ProjectPath("config/account.local.txt"), ios::in);
	string fieldKey;
	string fieldValue;
	char dataLine[256];
	if (!file1)
	{
		cout << "配置文件不存在" << endl;
		return;
	}
	else
	{
		while (file1.getline(dataLine, sizeof(dataLine), '\n'))
		{
			int length = strlen(dataLine);
			char tmp[128];
			for (int i = 0, j = 0, count = 0; i < length + 1; i++)
			{
				if (dataLine[i] != ',' && dataLine[i] != '\0')
					tmp[j++] = dataLine[i];
				else
				{
					tmp[j] = '\0';
					count++;
					j = 0;
					switch (count)
					{
					case 1:
						fieldKey = tmp;
						break;
					case 2:
						fieldValue = tmp;
					default:
						break;
					}
				}
			}
			accountmap.insert(make_pair(fieldKey, fieldValue));
		}
	}
	file1.close();
} 
