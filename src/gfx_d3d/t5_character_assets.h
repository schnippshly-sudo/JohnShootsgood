#pragma once

#include <database/db_t5_oat_provider.h>
#include <memory>
#include <string>

// Character-owned archive context. It never creates a T5 world or collision
// provider. Views retain their individual zone owners across map changes.
class T5CharacterAssets
{
public:
    static std::shared_ptr<T5CharacterAssets> Acquire(std::string &error);
    bool Resolve(uint32_t type,const std::string &name,DBT5AssetView &view,std::string &error) const;
    DBT5OatAssetProvider &Provider() { return provider; }
    const std::string &Installation() const { return installation; }
private:
    bool Open(std::string &error);
    DBT5OatAssetProvider provider;
    DBT5ResolutionContext context;
    std::string installation;
};
