#include "timer.hpp"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

struct CsvRow {
    std::string thread_id;
    std::string key;
    unsigned long long count;
    unsigned long long total_ns;
    unsigned long long min_ns;
    unsigned long long max_ns;
    unsigned long long avg_ns;
};

std::vector<std::string> split_csv_line(const std::string& line)
{
    std::vector<std::string> fields;
    std::string field;
    bool in_quotes = false;

    for (std::string::size_type i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '"') {
            if (in_quotes && i + 1 < line.size() && line[i + 1] == '"') {
                field.push_back('"');
                ++i;
            } else {
                in_quotes = !in_quotes;
            }
        } else if (c == ',' && !in_quotes) {
            fields.push_back(field);
            field.clear();
        } else {
            field.push_back(c);
        }
    }

    fields.push_back(field);
    return fields;
}

std::vector<CsvRow> parse_csv(const std::string& csv)
{
    std::vector<CsvRow> rows;
    std::istringstream input(csv);
    std::string line;

    std::getline(input, line);
    while (std::getline(input, line)) {
        if (line.empty()) {
            continue;
        }

        const std::vector<std::string> fields = split_csv_line(line);
        if (fields.size() < 7) {
            continue;
        }

        CsvRow row;
        row.thread_id = fields[0];
        row.key = fields[1];
        row.count = std::strtoull(fields[2].c_str(), 0, 10);
        row.total_ns = std::strtoull(fields[3].c_str(), 0, 10);
        row.min_ns = std::strtoull(fields[4].c_str(), 0, 10);
        row.max_ns = std::strtoull(fields[5].c_str(), 0, 10);
        row.avg_ns = std::strtoull(fields[6].c_str(), 0, 10);
        rows.push_back(row);
    }

    return rows;
}

std::string to_csv(const supertime::Timer& timer)
{
    std::ostringstream output;
    timer.write_csv(output);
    return output.str();
}

const CsvRow* find_row(const std::vector<CsvRow>& rows, const std::string& key)
{
    for (std::vector<CsvRow>::const_iterator it = rows.begin(); it != rows.end(); ++it) {
        if (it->key == key) {
            return &(*it);
        }
    }

    return 0;
}

unsigned long long sum_count(const std::vector<CsvRow>& rows, const std::string& key)
{
    unsigned long long total = 0;
    for (std::vector<CsvRow>::const_iterator it = rows.begin(); it != rows.end(); ++it) {
        if (it->key == key) {
            total += it->count;
        }
    }

    return total;
}

unsigned int count_threads_for_key(const std::vector<CsvRow>& rows, const std::string& key)
{
    std::map<std::string, bool> threads;
    for (std::vector<CsvRow>::const_iterator it = rows.begin(); it != rows.end(); ++it) {
        if (it->key == key) {
            threads[it->thread_id] = true;
        }
    }

    return static_cast<unsigned int>(threads.size());
}

bool expect(bool condition, const std::string& message)
{
    if (!condition) {
        std::cerr << "FAILED: " << message << std::endl;
        return false;
    }

    std::cout << "PASSED: " << message << std::endl;
    return true;
}

void worker(supertime::Timer& timer, int iterations)
{
    for (int i = 0; i < iterations; ++i) {
        supertime::ScopedTimer scoped(timer, "threaded_work");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

}  // namespace

int main()
{
    bool ok = true;
    supertime::Timer timer;

    {
        supertime::ScopedTimer scoped(timer, "sleep_block");
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    timer.start("manual_block");
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    timer.stop("manual_block");

    for (int i = 0; i < 3; ++i) {
        timer.start("repeated_block");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        timer.stop("repeated_block");
    }

    ok = expect(!timer.stop("missing_start"), "stop returns false when key was not started") && ok;

    const int thread_count = 4;
    const int iterations_per_thread = 5;
    std::vector<std::thread> threads;
    for (int i = 0; i < thread_count; ++i) {
        threads.push_back(std::thread(worker, std::ref(timer), iterations_per_thread));
    }

    for (std::vector<std::thread>::iterator it = threads.begin(); it != threads.end(); ++it) {
        it->join();
    }

    {
        supertime::ScopedTimer scoped("default_timer_block");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    const std::string csv = to_csv(timer);
    const std::vector<CsvRow> rows = parse_csv(csv);

    const CsvRow* sleep_row = find_row(rows, "sleep_block");
    ok = expect(sleep_row != 0 && sleep_row->count == 1, "RAII timer records one sleep_block sample") && ok;
    ok = expect(sleep_row != 0 && sleep_row->total_ns > 0, "RAII timer records positive elapsed time") && ok;

    const CsvRow* manual_row = find_row(rows, "manual_block");
    ok = expect(manual_row != 0 && manual_row->count == 1, "manual start/stop records one sample") && ok;

    const CsvRow* repeated_row = find_row(rows, "repeated_block");
    ok = expect(repeated_row != 0 && repeated_row->count == 3, "repeated start/stop aggregates count") && ok;
    ok = expect(repeated_row != 0 && repeated_row->min_ns <= repeated_row->avg_ns && repeated_row->avg_ns <= repeated_row->max_ns,
                "repeated block min/avg/max are ordered") && ok;

    ok = expect(sum_count(rows, "threaded_work") == static_cast<unsigned long long>(thread_count * iterations_per_thread),
                "multi-threaded counts are aggregated") && ok;
    ok = expect(count_threads_for_key(rows, "threaded_work") == static_cast<unsigned int>(thread_count),
                "multi-threaded records keep separate thread ids") && ok;

    const std::string default_csv = to_csv(supertime::default_timer());
    const std::vector<CsvRow> default_rows = parse_csv(default_csv);
    const CsvRow* default_row = find_row(default_rows, "default_timer_block");
    ok = expect(default_row != 0 && default_row->count == 1, "default timer is usable through ScopedTimer") && ok;

    const std::string csv_path = "timer_test.csv";
    ok = expect(timer.write_csv_file(csv_path), "CSV file output succeeds") && ok;
    std::ifstream csv_file(csv_path.c_str());
    ok = expect(static_cast<bool>(csv_file), "CSV file can be opened for reading") && ok;

    std::cout << "\nTimer CSV:\n";
    timer.write_csv(std::cout);

    return ok ? 0 : 1;
}
