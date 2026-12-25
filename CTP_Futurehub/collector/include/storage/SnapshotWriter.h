#pragma once
#include "storage/SnapshotWal.h"
#include "DDBConfig.h"
#include "DolphinDB.h"
class SnapshotWriter {
    DDBConfig cfg;
    bool fixture;
    dolphindb::DBConnection db;
    std::string script(std::string) const;
public:
    explicit SnapshotWriter(DDBConfig c,bool test=false):cfg(c),fixture(test){}
    void connect();
    void send(const Batch&);
    void checkFixture();
};
