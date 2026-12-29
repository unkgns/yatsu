// Static ICU data loader for CoreCLR globalization.
#include "host_internal.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>

#include <unicode/ucnv.h>
#include <unicode/udata.h>
#include <unicode/ulocdata.h>
#include <unicode/utypes.h>

namespace {

uint8_t* g_icu_data = nullptr;

bool invariant_globalization_enabled() noexcept
{
    const char* v = std::getenv("DOTNET_SYSTEM_GLOBALIZATION_INVARIANT");
    if (!v || !v[0]) return false;
    const std::string_view sv(v);
    return sv == "1" || yatsu::iequals(sv, "true");
}

} // namespace

namespace yatsu::icu {

bool init(const char* icudata_path)
{
    if (invariant_globalization_enabled()) {
        yatsu_logf("yatsu: ICU bypassed (invariant globalization)\n");
        return true;
    }
    if (!icudata_path || !icudata_path[0]) return false;

    FILE* f = std::fopen(icudata_path, "rb");
    if (!f) {
        yatsu_logf("yatsu: failed to open ICU data %s\n", icudata_path);
        return false;
    }

    std::fseek(f, 0, SEEK_END);
    const long fsz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (fsz <= 0) {
        std::fclose(f);
        yatsu_logf("yatsu: invalid ICU data size (%ld) for %s\n", fsz, icudata_path);
        return false;
    }

    auto* data = static_cast<uint8_t*>(std::malloc(static_cast<size_t>(fsz)));
    if (!data) {
        std::fclose(f);
        yatsu_logf("yatsu: out of memory allocating %ld bytes for ICU data\n", fsz);
        return false;
    }

    const size_t rd = std::fread(data, 1, static_cast<size_t>(fsz), f);
    std::fclose(f);
    if (rd != static_cast<size_t>(fsz)) {
        std::free(data);
        yatsu_logf("yatsu: short read on ICU data %s (%zu/%ld)\n", icudata_path, rd, fsz);
        return false;
    }

    UErrorCode status = U_ZERO_ERROR;
    udata_setCommonData(data, &status);
    if (U_FAILURE(status)) {
        yatsu_logf("yatsu: udata_setCommonData failed: %s\n", u_errorName(status));
        std::free(data);
        return false;
    }
    g_icu_data = data;

    UVersionInfo cldr = {};
    ulocdata_getCLDRVersion(cldr, &status);
    if (U_FAILURE(status)) {
        yatsu_logf("yatsu: ICU CLDR query failed: %s\n", u_errorName(status));
        return false;
    }

    yatsu_logf(
        "yatsu: ICU ready (converter=%s, CLDR=%d.%d.%d.%d)\n", ucnv_getDefaultName(),
        cldr[0], cldr[1], cldr[2], cldr[3]
    );
    return true;
}

} // namespace yatsu::icu
