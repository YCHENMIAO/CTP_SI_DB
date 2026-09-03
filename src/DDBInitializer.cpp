#include "DDBInitializer.h"
#include <sstream>
#ifdef CTP_HAS_DDB_API
#include <DolphinDB.h>
#endif
DDBInitializer::DDBInitializer(const DDBConfig &c) : config_(c) {}
std::string DDBInitializer::buildInitializationScript() const {
  std::ostringstream s;
  // 脚本按“流表 -> DFS 库表 -> 订阅”的依赖顺序执行。
  // defined(..., SHARED) 用于检查共享变量；existsDatabase/existsTable
  // 只用于 DFS 对象，避免不同 DolphinDB 版本的 exists 重载差异。
  s << "streamName=`" << config_.schema.streamTable << ";\n"
    << "dbPath=\"" << config_.schema.database << "\";\n"
    << "tableName=`" << config_.schema.tickTable << ";\n"
    << "barTableName=`" << config_.schema.minuteBarTable << ";\n"
    << "vpTableName=`" << config_.schema.vpTable << ";\n"
    << "vpManifestName=`" << config_.schema.vpManifestTable << ";\n"
    << "footprintTableName=`" << config_.schema.footprintTable << ";\n"
    << "subName=\"" << config_.schema.subscription << "\";\n"
    << "cols=`tickId`tradingDay`actionDay`symbol`exchange`eventTime`recvTime`"
       "lastPrice`volume`turnover`openInterest`bidPrice1`bidVolume1`askPrice1`"
       "askVolume1;\n"
    << "types=[LONG,DATE,DATE,SYMBOL,SYMBOL,TIMESTAMP,TIMESTAMP,DOUBLE,LONG,"
       "DOUBLE,DOUBLE,DOUBLE,INT,DOUBLE,INT];\n"
    << "monthBoundaries=temporalAdd(2019.01.01,0..204,`M);\n"
    << "if(!defined(string(streamName), SHARED)){\n"
    << "  share(streamTable(1000000:0,cols,types),streamName);\n"
    << "};\n"
    << "if(!existsDatabase(dbPath)){\n"
    << "  database(dbPath,RANGE,monthBoundaries,engine=`TSDB);\n"
    << "};\n"
    << "db=database(dbPath);\n"
    << "dbSchema=schema(db);\n"
    << "if(string(dbSchema.engineType)!=\"TSDB\" || "
       "string(dbSchema.partitionTypeName)!=\"RANGE\" || "
       "size(dbSchema.partitionSchema)!=205 || "
       "dbSchema.partitionSchema[0]!=2019.01.01 || "
       "dbSchema.partitionSchema[204]!=2036.01.01){\n"
    << "  throw \"Incompatible DolphinDB database schema: expected TSDB "
       "monthly RANGE partitions from 2019.01.01 to 2036.01.01\";\n"
    << "};\n"
    << "if(!existsTable(dbPath,tableName)){\n"
    << "  compression=dict(`eventTime`recvTime`volume,"
       "[\"delta\",\"delta\",\"delta\"]);\n"
    << "  db.createPartitionedTable(table(1:0,cols,types),tableName,"
       "`tradingDay,compression,`symbol`eventTime,ALL);\n"
    << "};\n"
    << "barCols=`tradingDay`symbol`exchange`barStart`open`high`low`close`"
       "cumVolume`cumTurnover`openInterest`tickCount`firstEventTime`"
       "firstRecvTime`firstTickId`lastEventTime`lastRecvTime`lastTickId;\n"
    << "barTypes=[DATE,SYMBOL,SYMBOL,TIMESTAMP,DOUBLE,DOUBLE,DOUBLE,DOUBLE,"
       "LONG,DOUBLE,DOUBLE,LONG,TIMESTAMP,TIMESTAMP,LONG,TIMESTAMP,"
       "TIMESTAMP,LONG];\n"
    << "if(!existsTable(dbPath,barTableName)){\n"
    << "  barCompression=dict(`barStart`cumVolume`firstEventTime`firstRecvTime`"
       "firstTickId`lastEventTime`lastRecvTime`lastTickId,"
       "[\"delta\",\"delta\",\"delta\",\"delta\",\"delta\",\"delta\","
       "\"delta\",\"delta\"]);\n"
    << "  db.createPartitionedTable(table(1:0,barCols,barTypes),barTableName,"
       "`tradingDay,barCompression,`symbol`barStart,LAST);\n"
    << "};\n"
    << "barSchema=schema(loadTable(dbPath,barTableName));\n"
    << "if(!all(string(barSchema.colDefs.name)==string(barCols)) || "
       "string(barSchema.engineType)!=\"TSDB\" || "
       "!all(string(barSchema.partitionColumnName)==\"tradingDay\") || "
       "!all(string(barSchema.sortColumns)==[\"symbol\",\"barStart\"]) || "
       "string(barSchema.keepDuplicates)!=\"LAST\"){\n"
    << "  throw \"Incompatible DolphinDB bar_1m table schema\";\n"
    << "};\n"
    << "vpCols=`tradingDay`symbol`barStart`revision`levelIndex`priceLevel`"
       "volume`tickCount;\n"
    << "vpTypes=[DATE,SYMBOL,TIMESTAMP,LONG,LONG,DOUBLE,LONG,INT];\n"
    << "if(!existsTable(dbPath,vpTableName)){\n"
    << "  vpCompression=dict(`barStart`revision`levelIndex`volume,"
       "[\"delta\",\"delta\",\"delta\",\"delta\"]);\n"
    << "  db.createPartitionedTable(table(1:0,vpCols,vpTypes),vpTableName,"
       "`tradingDay,vpCompression,`symbol`barStart`revision`levelIndex,LAST);\n"
    << "};\n"
    << "vpSchema=schema(loadTable(dbPath,vpTableName));\n"
    << "if(!all(string(vpSchema.colDefs.name)==string(vpCols)) || "
       "!all(string(vpSchema.colDefs.typeString)==[\"DATE\",\"SYMBOL\","
       "\"TIMESTAMP\",\"LONG\",\"LONG\",\"DOUBLE\",\"LONG\",\"INT\"]) || "
       "!all(string(vpSchema.partitionColumnName)==\"tradingDay\") || "
       "!all(string(vpSchema.sortColumns)==[\"symbol\",\"barStart\","
       "\"revision\",\"levelIndex\"]) || string(vpSchema.keepDuplicates)!="
       "\"LAST\"){ throw \"Incompatible DolphinDB vp_1m table schema\"; };\n"
    << "vpmCols=`tradingDay`symbol`barStart`revision`priceTick`binSize`"
       "totalVolume`unclassifiedVolume`levelCount`firstEventTime`firstRecvTime`"
       "firstTickId`lastEventTime`lastRecvTime`lastTickId`generatedAt;\n"
    << "vpmTypes=[DATE,SYMBOL,TIMESTAMP,LONG,DOUBLE,DOUBLE,LONG,LONG,INT,"
       "TIMESTAMP,TIMESTAMP,LONG,TIMESTAMP,TIMESTAMP,LONG,TIMESTAMP];\n"
    << "if(!existsTable(dbPath,vpManifestName)){\n"
    << "  vpmCompression=dict(`barStart`revision`totalVolume`firstEventTime`"
       "firstRecvTime`firstTickId`lastEventTime`lastRecvTime`lastTickId`generatedAt,"
       "[\"delta\",\"delta\",\"delta\",\"delta\",\"delta\",\"delta\","
       "\"delta\",\"delta\",\"delta\",\"delta\"]);\n"
    << "  db.createPartitionedTable(table(1:0,vpmCols,vpmTypes),vpManifestName,"
       "`tradingDay,vpmCompression,`symbol`barStart`revision,LAST);\n"
    << "};\n"
    << "vpmSchema=schema(loadTable(dbPath,vpManifestName));\n"
    << "if(!all(string(vpmSchema.colDefs.name)==string(vpmCols)) || "
       "!all(string(vpmSchema.colDefs.typeString)==[\"DATE\",\"SYMBOL\","
       "\"TIMESTAMP\",\"LONG\",\"DOUBLE\",\"DOUBLE\",\"LONG\",\"LONG\","
       "\"INT\",\"TIMESTAMP\",\"TIMESTAMP\",\"LONG\",\"TIMESTAMP\","
       "\"TIMESTAMP\",\"LONG\",\"TIMESTAMP\"]) || "
       "!all(string(vpmSchema.partitionColumnName)==\"tradingDay\") || "
       "!all(string(vpmSchema.sortColumns)==[\"symbol\",\"barStart\",\"revision\"]) || "
       "string(vpmSchema.keepDuplicates)!=\"LAST\"){ "
       "throw \"Incompatible DolphinDB vp_1m_manifest table schema\"; };\n"
    << "fpCols=`tradingDay`symbol`barStart`priceTick`volumeMultiple`baseLevel`"
       "buyVolumes`sellVolumes`delta`totalVolume`unclassifiedVolume`queueSlackVolume`"
       "expansionTicks`algorithmVersion`lastEventTime`lastRecvTime`lastTickId`generatedAt;\n"
    << "fpTypes=[DATE,SYMBOL,TIMESTAMP,DOUBLE,INT,LONG,LONG[],LONG[],LONG,LONG,LONG,LONG,INT,INT,TIMESTAMP,TIMESTAMP,LONG,TIMESTAMP];\n"
    << "if(!existsTable(dbPath,footprintTableName)){\n"
    << "  fpCompression=dict(`barStart`baseLevel`delta`totalVolume`lastEventTime`lastRecvTime`lastTickId`generatedAt,[\"delta\",\"delta\",\"delta\",\"delta\",\"delta\",\"delta\",\"delta\",\"delta\"]);\n"
    << "  db.createPartitionedTable(table(1:0,fpCols,fpTypes),footprintTableName,`tradingDay,fpCompression,`symbol`barStart,LAST);\n"
    << "};\n"
    << "fpSchema=schema(loadTable(dbPath,footprintTableName));\n"
    << "if(!all(string(fpSchema.colDefs.name)==string(fpCols)) || !all(string(fpSchema.partitionColumnName)==\"tradingDay\") || !all(string(fpSchema.sortColumns)==[\"symbol\",\"barStart\"]) || string(fpSchema.keepDuplicates)!=\"LAST\"){throw \"Incompatible DolphinDB footprint_1m table schema\";};\n"
    << "tickSchema=schema(loadTable(dbPath,tableName));\n"
    << "expectedTypes=[\"LONG\",\"DATE\",\"DATE\",\"SYMBOL\",\"SYMBOL\","
       "\"TIMESTAMP\",\"TIMESTAMP\",\"DOUBLE\",\"LONG\",\"DOUBLE\","
       "\"DOUBLE\",\"DOUBLE\",\"INT\",\"DOUBLE\",\"INT\"];\n"
    << "actualTypes=string(tickSchema.colDefs.typeString);\n"
    << "if(!all(string(tickSchema.colDefs.name)==string(cols)) || "
       "!all(actualTypes==expectedTypes) || "
       "string(tickSchema.engineType)!=\"TSDB\" || "
       "!all(string(tickSchema.partitionColumnName)==\"tradingDay\") || "
       "!all(string(tickSchema.sortColumns)==[\"symbol\",\"eventTime\"]) || "
       "string(tickSchema.keepDuplicates)!=\"ALL\"){\n"
    << "  throw \"Incompatible DolphinDB tick table schema\";\n"
    << "};\n"
    // 订阅由 topic 唯一标识。只在对应 topic 不存在时创建，保证重复启动幂等。
    << "workers=getStreamingStat().subWorkers;\n"
    << "subExists=false;\n"
    << "if(rows(workers)>0){\n"
    << "  topicSuffix=\"/\"+string(streamName)+\"/\"+subName;\n"
    << "  subExists=any(endsWith(string(workers.topic),topicSuffix));\n"
    << "};\n"
    << "if(!subExists){\n"
    << "  subscribeTable(tableName=string(streamName),actionName=subName,"
       "offset=-1,handler=loadTable(dbPath,tableName),msgAsTable=true,"
       "batchSize=500,throttle=0.1);\n"
    << "};\n"
    << "true";
  return s.str();
}
bool DDBInitializer::connect() {
#ifdef CTP_HAS_DDB_API
  dolphindb::DBConnection connection;
  try {
    // 初始化连接是短连接：脚本提交完成后即可销毁，Writer 会维护自己的长连接。
    connected_ = connection.connect(config_.host, config_.port, config_.user,
                                    config_.password);
    if (connected_) {
      try {
      connection.run(buildInitializationScript());
      } catch (const std::exception &e) {
        error_ = e.what();
        connected_ = false;
        writerEnabled_ = false;
      }
    }
  } catch (const std::exception &e) {
    // 初始化失败仅使旁路进入降级状态，错误文本交给 main.cpp 告警。
    error_ = e.what();
    connected_ = false;
  }
#else
  // 未安装 SDK 时仍保留本地策略链路的可构建、可运行能力。
  error_ = "DolphinDB C++ SDK was not found at build time";
  connected_ = false;
#endif
  return connected_;
}
DDBInitResult DDBInitializer::initialize() {
  DDBInitResult r;
  r.available = connect();
  r.writerEnabled = writerEnabled_;
  r.error = error_;
  return r;
}

namespace {
#ifdef CTP_HAS_DDB_API
bool RunBoolean(const DDBConfig &config, const std::string &script) {
  try {
    dolphindb::DBConnection connection;
    if (!connection.connect(config.host, config.port, config.user,
                            config.password))
      return false;
    return connection.run(script)->getBool();
  } catch (...) {
    return false;
  }
}
#endif
} // namespace

bool DDBInitializer::ensureStreamTable() {
#ifdef CTP_HAS_DDB_API
  return RunBoolean(config_, "defined(\"" + config_.schema.streamTable +
                                 "\",SHARED)");
#else
  return false;
#endif
}
bool DDBInitializer::ensureDfsDatabase() {
#ifdef CTP_HAS_DDB_API
  return RunBoolean(config_, "existsDatabase(\"" + config_.schema.database +
                                 "\")");
#else
  return false;
#endif
}
bool DDBInitializer::ensureDfsTickTable() {
#ifdef CTP_HAS_DDB_API
  return RunBoolean(config_, "existsTable(\"" + config_.schema.database +
                                 "\",`" + config_.schema.tickTable + ")");
#else
  return false;
#endif
}
bool DDBInitializer::validateStreamSchema() {
#ifdef CTP_HAS_DDB_API
  const std::string expected =
      "`tickId`tradingDay`actionDay`symbol`exchange`eventTime`recvTime`"
      "lastPrice`volume`turnover`openInterest`bidPrice1`bidVolume1`askPrice1`"
      "askVolume1";
  return RunBoolean(config_,
                    "s=schema(objByName(\"" + config_.schema.streamTable +
                        "\"));all(string(s.colDefs.name)==string(" + expected +
                        "))");
#else
  return false;
#endif
}
bool DDBInitializer::validateDfsSchema() {
#ifdef CTP_HAS_DDB_API
  const std::string db = config_.schema.database;
  const std::string table = config_.schema.tickTable;
  return RunBoolean(
      config_, "d=schema(database(\"" + db +
                   "\"));t=schema(loadTable(\"" + db + "\",`" + table +
                   "));string(d.engineType)==\"TSDB\" && "
                   "string(d.partitionTypeName)==\"RANGE\" && "
                   "size(d.partitionSchema)==205 && "
                   "d.partitionSchema[0]==2019.01.01 && "
                   "d.partitionSchema[204]==2036.01.01 && "
                   "string(t.partitionColumnName)==\"tradingDay\" && "
                   "all(string(t.sortColumns)==[\"symbol\",\"eventTime\"]) "
                   "&& string(t.keepDuplicates)==\"ALL\"");
#else
  return false;
#endif
}
bool DDBInitializer::ensurePersistenceSubscription() {
  return isSubscriptionRunning() || restartSubscription();
}
bool DDBInitializer::isSubscriptionRunning() {
#ifdef CTP_HAS_DDB_API
  const std::string suffix = "/" + config_.schema.streamTable + "/" +
                             config_.schema.subscription;
  return RunBoolean(config_,
                    "w=getStreamingStat().subWorkers;rows(w)>0 && "
                    "any(endsWith(string(w.topic),\"" + suffix + "\"))");
#else
  return false;
#endif
}
bool DDBInitializer::restartSubscription() {
#ifdef CTP_HAS_DDB_API
  const std::string script =
      "subscribeTable(tableName=\"" + config_.schema.streamTable +
      "\",actionName=\"" + config_.schema.subscription +
      "\",offset=-1,handler=loadTable(\"" + config_.schema.database +
      "\",`" + config_.schema.tickTable +
      "),msgAsTable=true,batchSize=500,throttle=0.1);true";
  return RunBoolean(config_, script);
#else
  return false;
#endif
}
