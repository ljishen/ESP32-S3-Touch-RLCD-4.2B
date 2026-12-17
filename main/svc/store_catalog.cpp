#include "svc/store_catalog.h"

#include <algorithm>

#include "core/app_manifest.h"
#include "core/json.h"
#include "core/p256.h"
#include "core/sha256.h"

namespace svc::store {

namespace {

// tools/store_publish.py signs with the first; the second is kept offline.
// Their private halves are never in this repository.
constexpr std::array<core::p256::PublicKey, 2> kKeys = {{
    {0x04, 0x44, 0x10, 0x0f, 0x5f, 0x0e, 0xb8, 0x94, 0xaf, 0x66, 0x9e, 0x3d, 0x02, 0x0f, 0xc8, 0x69, 0xa0,
     0x0c, 0x44, 0xf5, 0xde, 0xaf, 0xf1, 0xf5, 0x9c, 0x44, 0xa0, 0x66, 0xe4, 0x31, 0x3b, 0x4c, 0x87,
     0x16, 0x04, 0x99, 0xf2, 0x1e, 0xd2, 0xfc, 0xb1, 0x8f, 0xdf, 0xde, 0x61, 0x08, 0xee, 0x13, 0xf9,
     0xb8, 0xdd, 0x7e, 0xdb, 0xc0, 0x2b, 0x40, 0x05, 0xf1, 0x59, 0x1a, 0x10, 0xbf, 0x60, 0x80, 0x8e},
    {0x04, 0xfb, 0x72, 0xae, 0xdb, 0x9d, 0x39, 0x0b, 0xa5, 0xe4, 0x4e, 0xee, 0xaa, 0x44, 0x80, 0x81, 0x41,
     0x1c, 0x44, 0x9e, 0x7b, 0xad, 0x10, 0x38, 0xd2, 0x2f, 0xf2, 0x85, 0xb1, 0xd1, 0x93, 0x84, 0x0f,
     0x31, 0x48, 0xdb, 0x8f, 0xd9, 0xec, 0x19, 0x41, 0x19, 0x7c, 0xef, 0x0d, 0x54, 0x51, 0xdd, 0x15,
     0x8d, 0x3a, 0xc5, 0x77, 0x54, 0xce, 0xfc, 0xe9, 0xe7, 0x65, 0x6a, 0x29, 0x9c, 0x99, 0x44, 0xfe},
}};

bool hexDigest(const std::string& hex, std::array<uint8_t, 32>& out) {
    if (hex.size() != 64) return false;
    for (size_t i = 0; i < 32; ++i) {
        int value = 0;
        for (char c : {hex[2 * i], hex[2 * i + 1]}) {
            int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            if (digit < 0) return false;
            value = value * 16 + digit;
        }
        out[i] = static_cast<uint8_t>(value);
    }
    return true;
}

bool readFile(const core::Json& file, size_t maxBytes, FileRef& out) {
    int64_t size = file["size"].asInt(-1);
    if (size < 1 || size > static_cast<int64_t>(maxBytes) || !hexDigest(file["sha256"].asString(), out.sha256)) return false;
    out.size = static_cast<uint32_t>(size);
    return true;
}

bool readListing(const core::Json& app, Listing& out, std::string& error) {
    out.id = app["id"].asString();
    if (!core::validAppId(out.id)) {
        error = "an app id is not valid";
        return false;
    }
    out.version = app["version"].asString();
    if (!core::validAppVersion(out.version)) {
        error = out.id + ": version must be MAJOR.MINOR.PATCH";
        return false;
    }
    int64_t api = app["api"].asInt(-1);
    if (api < 1 || api > kMaxApi) {
        error = out.id + ": api out of range";
        return false;
    }
    out.api = static_cast<int>(api);
    if (!core::readAppName(app["name"], out.nameZh, out.nameEn)) {
        error = out.id + ": name is not valid";
        return false;
    }
    const core::Json& files = app["files"];
    if (!files.isObject() || files.size() != kPackageFiles.size()) {
        error = out.id + ": files must be " + std::to_string(kPackageFiles.size());
        return false;
    }
    for (size_t i = 0; i < kPackageFiles.size(); ++i) {
        const PackageFile& kind = kPackageFiles[i];
        if (!readFile(files[kind.name], kind.maxBytes, out.files[i])) {
            error = out.id + ": " + kind.name + " needs a size of 1 to " + std::to_string(kind.maxBytes) +
                    " bytes and a sha256";
            return false;
        }
    }
    const core::Json& subtitle = app["subtitle"];
    if (!subtitle.isNull() && !core::readLocalized(subtitle, kMaxSubtitleBytes, out.subtitleZh, out.subtitleEn)) {
        error = out.id + ": subtitle is not valid";
        return false;
    }
    const std::string& category = app["category"].asString();
    for (size_t i = 0; i < kCategories.size(); ++i) {
        if (category == kCategories[i]) out.category = static_cast<int>(i);
    }
    const core::Json& extras = app["extras"];
    if (!extras.isNull() && !extras.isObject()) {
        error = out.id + ": extras must be an object";
        return false;
    }
    const core::Json& details = extras[kDetailsFile];
    if (!details.isNull() && !readFile(details, kMaxDetailsBytes, out.details)) {
        error = out.id + ": " + kDetailsFile + " needs a size of 1 to " + std::to_string(kMaxDetailsBytes) +
                " bytes and a sha256";
        return false;
    }
    return true;
}

}  // namespace

uint32_t Listing::bytes() const {
    uint32_t total = 0;
    for (const FileRef& file : files) total += file.size;
    return total;
}

const Listing* Catalog::find(std::string_view id) const {
    auto it = std::find_if(apps.begin(), apps.end(), [&](const Listing& l) { return l.id == id; });
    return it == apps.end() ? nullptr : &*it;
}

bool Catalog::isRevoked(std::string_view id, std::string_view version) const {
    return std::any_of(revoked.begin(), revoked.end(),
                       [&](const auto& r) { return r.first == id && r.second == version; });
}

bool verifySignature(std::string_view text, std::string_view signature) {
    if (signature.size() != sizeof(core::p256::Signature)) return false;
    core::Sha256 sha;
    sha.update(text.data(), text.size());
    const std::array<uint8_t, 32> digest = sha.finish();
    core::p256::Signature sig;
    std::copy(signature.begin(), signature.end(), sig.begin());
    return std::any_of(kKeys.begin(), kKeys.end(),
                       [&](const core::p256::PublicKey& key) { return core::p256::verify(key, digest, sig); });
}

bool parseCatalog(std::string_view text, Catalog& out, std::string& error) {
    out = {};
    bool ok = false;
    const core::Json catalog = core::Json::parse(text, &ok);
    if (!ok || !catalog.isObject() || catalog["format"].asInt(0) != 1) {
        error = "not a catalog of format 1";
        return false;
    }
    out.serial = catalog["serial"].asInt(0);
    if (out.serial <= 0) {
        error = "serial must be positive";
        return false;
    }
    const core::Json& apps = catalog["apps"];
    const core::Json& revoked = catalog["revoked"];
    if (!apps.isArray() || apps.size() > kMaxCatalogApps || !revoked.isArray() || revoked.size() > kMaxRevoked) {
        error = "apps or revoked missing or too long";
        return false;
    }
    for (const core::Json& item : revoked.items()) {
        const std::string& id = item["id"].asString();
        const std::string& version = item["version"].asString();
        if (!core::validAppId(id) || !core::validAppVersion(version)) {
            error = "a revoked entry is not an id and a version";
            return false;
        }
        out.revoked.emplace_back(id, version);
    }
    // Only a shortcut for the icons: one out of shape is passed over, and the
    // list fetches each on its own, rather than the whole catalog refused.
    if (!readFile(catalog["icons"], kMaxIconsBytes, out.icons)) out.icons = {};
    uint32_t iconAt = 0;  // in the order of "apps", before they are sorted
    for (const core::Json& item : apps.items()) {
        Listing listing;
        if (!readListing(item, listing, error)) return false;
        listing.iconAt = iconAt;
        iconAt += listing.files[kIconFile].size;
        if (out.find(listing.id) != nullptr) {
            error = listing.id + " is listed twice";
            return false;
        }
        out.apps.push_back(std::move(listing));
    }
    if (out.icons.size != iconAt) out.icons = {};
    std::sort(out.apps.begin(), out.apps.end(), [](const Listing& a, const Listing& b) { return a.id < b.id; });
    return true;
}

bool parseDetails(std::string_view text, Details& out, std::string& error) {
    out = {};
    bool ok = false;
    const core::Json details = core::Json::parse(text, &ok);
    if (!ok || !details.isObject()) {
        error = "details are not a JSON object";
        return false;
    }
    out.text_.reserve(kMaxDetailsBytes);
    const std::pair<const char*, size_t> fields[] = {{"description", kMaxDescriptionBytes},
                                                     {"whats_new", kMaxWhatsNewBytes}};
    for (size_t f = 0; f < std::size(fields); ++f) {
        const core::Json& field = details[fields[f].first];
        if (field.isNull()) continue;
        std::string zh, en;
        if (!core::readLocalized(field, fields[f].second, zh, en)) {
            error = std::string(fields[f].first) + " is not valid";
            return false;
        }
        for (size_t lang = 0; lang < 2; ++lang) {
            const std::string& part = lang == 0 ? zh : en;
            out.parts_[2 * f + lang] = {static_cast<uint16_t>(out.text_.size()), static_cast<uint16_t>(part.size())};
            out.text_ += part;
        }
    }
    const core::Json& shots = details["screenshots"];
    if (shots.isNull()) return true;
    if (!shots.isArray() || shots.size() > kMaxScreenshots) {
        error = "screenshots must be a list of at most " + std::to_string(kMaxScreenshots);
        return false;
    }
    for (size_t i = 0; i < shots.size(); ++i) {
        if (!readFile(shots[i], kMaxScreenshotBytes, out.shots_[i])) {
            error = "screenshot " + std::to_string(i + 1) + " needs a size of 1 to " +
                    std::to_string(kMaxScreenshotBytes) + " bytes and a sha256";
            return false;
        }
    }
    out.shotCount_ = static_cast<uint8_t>(shots.size());
    return true;
}

}  // namespace svc::store
