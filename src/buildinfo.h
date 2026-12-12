#pragma once

struct BuildInfo {
    const char *version;
    const char *gitCommit;
    const char *buildTime;
    bool gitDirty;
};

extern const BuildInfo buildInfo;
