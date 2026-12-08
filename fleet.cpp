#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

struct Budget {
    unsigned limit;
    unsigned down = 0;
};

struct Device {
    std::string id, site, domain, state;
    unsigned priority;
};

struct Plan {
    unsigned parallel = 0;
    std::map<std::string, Budget> sites, domains;
    std::vector<Device> devices;
};

static bool id_ok(const std::string &s) {
    return !s.empty() && s.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == std::string::npos;
}

static unsigned number(const std::string &s) {
    unsigned n = 0;
    auto r = std::from_chars(s.data(), s.data() + s.size(), n);
    if (r.ec != std::errc{} || r.ptr != s.data() + s.size() || n > 1000000)
        throw std::runtime_error("expected integer in [0,1000000]");
    return n;
}

static std::vector<std::string> fields(const std::string &line) {
    std::vector<std::string> out;
    std::size_t start = 0;
    for (std::size_t e; (e = line.find('\t', start)) != std::string::npos; start = e + 1)
        out.push_back(line.substr(start, e - start));
    out.push_back(line.substr(start));
    return out;
}

static Plan parse(std::istream &in) {
    Plan p;
    bool have_parallel = false;
    std::set<std::string> ids;
    std::string line;
    unsigned line_no = 0;
    while (std::getline(in, line)) {
        ++line_no;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.front() == '#') continue;
        try {
            const auto v = fields(line);
            if (v[0] == "parallel" && v.size() == 2) {
                if (have_parallel) throw std::runtime_error("duplicate parallel limit");
                p.parallel = number(v[1]);
                if (!p.parallel) throw std::runtime_error("parallel limit must be positive");
                have_parallel = true;
            } else if ((v[0] == "site" || v[0] == "domain") && v.size() == 3) {
                if (!id_ok(v[1])) throw std::runtime_error("invalid budget identifier");
                auto &budgets = v[0] == "site" ? p.sites : p.domains;
                if (!budgets.emplace(v[1], Budget{number(v[2])}).second)
                    throw std::runtime_error("duplicate " + v[0] + " budget: " + v[1]);
            } else if (v[0] == "device" && v.size() == 6) {
                if (!id_ok(v[1]) || !id_ok(v[2]) || !id_ok(v[3]))
                    throw std::runtime_error("invalid device, site or domain identifier");
                if (v[4] != "pending" && v[4] != "healthy" && v[4] != "offline")
                    throw std::runtime_error("expected pending, healthy or offline state");
                if (!ids.insert(v[1]).second) throw std::runtime_error("duplicate device: " + v[1]);
                if (p.devices.size() >= 1000000) throw std::runtime_error("too many devices");
                p.devices.push_back({v[1], v[2], v[3], v[4], number(v[5])});
            } else {
                throw std::runtime_error("unknown record or wrong field count");
            }
        } catch (const std::exception &e) {
            throw std::runtime_error("line " + std::to_string(line_no) + ": " + e.what());
        }
    }
    if (!in.eof()) throw std::runtime_error("error reading input");
    if (!have_parallel) throw std::runtime_error("missing parallel limit");
    for (const auto &d : p.devices) {
        if (p.sites.count(d.site) == 0)
            throw std::runtime_error(d.id + ": unknown site " + d.site);
        if (p.domains.count(d.domain) == 0)
            throw std::runtime_error(d.id + ": unknown domain " + d.domain);
        if (d.state == "offline") {
            ++p.sites.at(d.site).down;
            ++p.domains.at(d.domain).down;
        }
    }
    return p;
}

static unsigned available(const Budget &b) {
    return b.down >= b.limit ? 0 : b.limit - b.down;
}

static int report(Plan &p) {
    std::cout << "kind\twave_or_scope\tid\tdetail\n";
    unsigned over = 0;
    for (const auto scope : {"site", "domain"}) {
        const auto &budgets = std::string(scope) == "site" ? p.sites : p.domains;
        for (const auto &[name, budget] : budgets) {
            if (budget.down <= budget.limit) continue;
            ++over;
            std::cout << "over_budget\t" << scope << '\t' << name << '\t'
                      << budget.down << '/' << budget.limit << " offline\n";
        }
    }
    std::vector<Device> pending;
    for (const auto &d : p.devices)
        if (d.state == "pending") pending.push_back(d);
    std::sort(pending.begin(), pending.end(), [](const Device &a, const Device &b) {
        return a.priority != b.priority ? a.priority > b.priority : a.id < b.id;
    });
    unsigned blocked = 0;
    std::vector<const Device *> wait;
    for (const auto &d : pending) {
        const bool site_full = !available(p.sites.at(d.site));
        const bool domain_full = !available(p.domains.at(d.domain));
        if (site_full || domain_full) {
            ++blocked;
            std::cout << "blocked\t-\t" << d.id << '\t';
            if (site_full) std::cout << "site:" << d.site;
            if (site_full && domain_full) std::cout << ',';
            if (domain_full) std::cout << "domain:" << d.domain;
            std::cout << '\n';
        } else {
            wait.push_back(&d);
        }
    }

    // First fit in priority order. The first globally non-full wave can advance
    // monotonically; retain counts per wave for independent crossed constraints.
    struct Wave {
        unsigned size = 0;
        std::map<std::string, unsigned> sites, domains;
    };
    std::vector<Wave> waves;
    std::size_t first = 0;
    for (const auto *d : wait) {
        const auto slots_site = available(p.sites.at(d->site));
        const auto slots_domain = available(p.domains.at(d->domain));
        auto has_slot = [](const auto &counts, const auto &key, unsigned slots) {
            auto it = counts.find(key);
            return it == counts.end() || it->second < slots;
        };
        std::size_t n = first;
        for (; n < waves.size(); ++n)
            if (waves[n].size < p.parallel &&
                has_slot(waves[n].sites, d->site, slots_site) &&
                has_slot(waves[n].domains, d->domain, slots_domain)) break;
        if (n == waves.size()) waves.emplace_back();
        auto &w = waves[n];
        ++w.size;
        ++w.sites[d->site];
        ++w.domains[d->domain];
        while (first < waves.size() && waves[first].size == p.parallel) ++first;
        std::cout << "scheduled\t" << n + 1 << '\t' << d->id << "\tsite:"
                  << d->site << ",domain:" << d->domain << ",priority:" << d->priority << '\n';
    }
    std::cout << "summary\t-\t-\tscheduled=" << wait.size() << ",blocked=" << blocked
              << ",waves=" << waves.size() << ",over_budget=" << over << '\n';
    return blocked || over ? 1 : 0;
}

int main(int argc, char **argv) {
    if (argc == 2 && std::string(argv[1]) == "--help") {
        std::cout << "Usage: fleet-rollout-budget PLAN.tsv (or - for stdin)\n";
        return 0;
    }
    if (argc != 2) {
        std::cerr << "Usage: fleet-rollout-budget PLAN.tsv (or - for stdin)\n";
        return 2;
    }
    try {
        if (std::string(argv[1]) == "-") {
            auto p = parse(std::cin);
            return report(p);
        }
        std::ifstream in(argv[1]);
        if (!in) throw std::runtime_error("cannot open input file");
        auto p = parse(in);
        return report(p);
    } catch (const std::exception &e) {
        std::cerr << "fleet-rollout-budget: " << e.what() << '\n';
        return 2;
    }
}
