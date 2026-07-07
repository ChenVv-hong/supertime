#ifndef SUPERTIME_TIMER_HPP
#define SUPERTIME_TIMER_HPP

#include <atomic>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <ostream>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace supertime {

class Timer {
public:
    typedef std::chrono::steady_clock clock_type;

    struct Record {
        std::atomic<std::uint64_t> count;
        std::atomic<std::uint64_t> total_ns;
        std::atomic<std::uint64_t> min_ns;
        std::atomic<std::uint64_t> max_ns;

        Record()
            : count(0),
              total_ns(0),
              min_ns(std::numeric_limits<std::uint64_t>::max()),
              max_ns(0) {}

        void reset()
        {
            count.store(0, std::memory_order_relaxed);
            total_ns.store(0, std::memory_order_relaxed);
            min_ns.store(std::numeric_limits<std::uint64_t>::max(), std::memory_order_relaxed);
            max_ns.store(0, std::memory_order_relaxed);
        }
    };

    struct RecordSnapshot {
        std::uint64_t count;
        std::uint64_t total_ns;
        std::uint64_t min_ns;
        std::uint64_t max_ns;

        RecordSnapshot()
            : count(0), total_ns(0), min_ns(0), max_ns(0) {}
    };

    void start(const std::string& key)
    {
        const clock_type::time_point now = clock_type::now();
        const ThreadDataPtr data = get_thread_data();

        std::lock_guard<std::mutex> lock(data->mutex);
        data->active[key] = now;
    }

    bool stop(const std::string& key)
    {
        const clock_type::time_point now = clock_type::now();
        const ThreadDataPtr data = get_thread_data();
        std::uint64_t elapsed_ns = 0;
        RecordPtr record;

        {
            std::lock_guard<std::mutex> lock(data->mutex);

            typename ActiveMap::iterator active_it = data->active.find(key);
            if (active_it == data->active.end()) {
                return false;
            }

            elapsed_ns = static_cast<std::uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(now - active_it->second).count());
            data->active.erase(active_it);

            record = get_or_create_record(data->records, key);
        }

        record->count.fetch_add(1, std::memory_order_relaxed);
        record->total_ns.fetch_add(elapsed_ns, std::memory_order_relaxed);
        update_min(record->min_ns, elapsed_ns);
        update_max(record->max_ns, elapsed_ns);

        return true;
    }

    void reset()
    {
        const std::vector<ThreadDataPtr> data = snapshot_thread_data();
        for (typename std::vector<ThreadDataPtr>::const_iterator it = data.begin(); it != data.end(); ++it) {
            std::lock_guard<std::mutex> lock((*it)->mutex);
            (*it)->active.clear();
            (*it)->records.clear();
        }
    }

    void write_csv(std::ostream& output) const
    {
        const std::vector<SnapshotRecord> snapshot = snapshot_records();

        output << "thread_id,key,count,total_ns,min_ns,max_ns,avg_ns,total_ms,avg_ms\n";
        for (typename std::vector<SnapshotRecord>::const_iterator it = snapshot.begin(); it != snapshot.end(); ++it) {
            const RecordSnapshot& record = it->record;
            const std::uint64_t min_ns = record.count == 0 ? 0 : record.min_ns;
            const std::uint64_t avg_ns = record.count == 0 ? 0 : record.total_ns / record.count;

            output << csv_escape(thread_id_to_string(it->thread_id)) << ','
                   << csv_escape(it->key) << ','
                   << record.count << ','
                   << record.total_ns << ','
                   << min_ns << ','
                   << record.max_ns << ','
                   << avg_ns << ','
                   << ns_to_ms(record.total_ns) << ','
                   << ns_to_ms(avg_ns) << '\n';
        }
    }

    bool write_csv_file(const std::string& path) const
    {
        std::ofstream file(path.c_str());
        if (!file) {
            return false;
        }

        write_csv(file);
        return static_cast<bool>(file);
    }

private:
    typedef std::unordered_map<std::string, clock_type::time_point> ActiveMap;
    typedef std::shared_ptr<Record> RecordPtr;
    typedef std::unordered_map<std::string, RecordPtr> RecordMap;

    struct ThreadData {
        mutable std::mutex mutex;
        ActiveMap active;
        RecordMap records;
    };

    typedef std::shared_ptr<ThreadData> ThreadDataPtr;
    typedef std::map<std::thread::id, ThreadDataPtr> ThreadDataMap;

    struct SnapshotRecord {
        std::thread::id thread_id;
        std::string key;
        RecordSnapshot record;
    };

    ThreadDataPtr get_thread_data()
    {
        const std::thread::id thread_id = std::this_thread::get_id();

        std::lock_guard<std::mutex> lock(mutex_);
        typename ThreadDataMap::iterator it = thread_data_.find(thread_id);
        if (it != thread_data_.end()) {
            return it->second;
        }

        ThreadDataPtr data(new ThreadData());
        thread_data_[thread_id] = data;
        return data;
    }

    std::vector<ThreadDataPtr> snapshot_thread_data() const
    {
        std::vector<ThreadDataPtr> result;

        std::lock_guard<std::mutex> lock(mutex_);
        result.reserve(thread_data_.size());
        for (typename ThreadDataMap::const_iterator it = thread_data_.begin(); it != thread_data_.end(); ++it) {
            result.push_back(it->second);
        }

        return result;
    }

    std::vector<SnapshotRecord> snapshot_records() const
    {
        std::vector<std::pair<std::thread::id, ThreadDataPtr> > data;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            data.reserve(thread_data_.size());
            for (typename ThreadDataMap::const_iterator it = thread_data_.begin(); it != thread_data_.end(); ++it) {
                data.push_back(std::make_pair(it->first, it->second));
            }
        }

        std::vector<SnapshotRecord> records;
        for (typename std::vector<std::pair<std::thread::id, ThreadDataPtr> >::const_iterator data_it = data.begin();
             data_it != data.end(); ++data_it) {
            std::lock_guard<std::mutex> lock(data_it->second->mutex);
            for (typename RecordMap::const_iterator record_it = data_it->second->records.begin();
                 record_it != data_it->second->records.end(); ++record_it) {
                SnapshotRecord snapshot;
                snapshot.thread_id = data_it->first;
                snapshot.key = record_it->first;
                snapshot.record = make_snapshot(*record_it->second);
                records.push_back(snapshot);
            }
        }

        return records;
    }

    static RecordPtr get_or_create_record(RecordMap& records, const std::string& key)
    {
        typename RecordMap::iterator it = records.find(key);
        if (it != records.end()) {
            return it->second;
        }

        RecordPtr record(new Record());
        records[key] = record;
        return record;
    }

    static RecordSnapshot make_snapshot(const Record& record)
    {
        RecordSnapshot snapshot;
        snapshot.count = record.count.load(std::memory_order_relaxed);
        snapshot.total_ns = record.total_ns.load(std::memory_order_relaxed);
        snapshot.min_ns = record.min_ns.load(std::memory_order_relaxed);
        snapshot.max_ns = record.max_ns.load(std::memory_order_relaxed);
        return snapshot;
    }

    static void update_min(std::atomic<std::uint64_t>& target, std::uint64_t value)
    {
        std::uint64_t current = target.load(std::memory_order_relaxed);
        while (value < current &&
               !target.compare_exchange_weak(current, value, std::memory_order_relaxed, std::memory_order_relaxed)) {
        }
    }

    static void update_max(std::atomic<std::uint64_t>& target, std::uint64_t value)
    {
        std::uint64_t current = target.load(std::memory_order_relaxed);
        while (value > current &&
               !target.compare_exchange_weak(current, value, std::memory_order_relaxed, std::memory_order_relaxed)) {
        }
    }

    static std::string thread_id_to_string(const std::thread::id& thread_id)
    {
        std::ostringstream stream;
        stream << thread_id;
        return stream.str();
    }

    static double ns_to_ms(std::uint64_t ns)
    {
        return static_cast<double>(ns) / 1000000.0;
    }

    static std::string csv_escape(const std::string& value)
    {
        bool needs_quotes = false;
        for (std::string::const_iterator it = value.begin(); it != value.end(); ++it) {
            if (*it == ',' || *it == '"' || *it == '\n' || *it == '\r') {
                needs_quotes = true;
                break;
            }
        }

        if (!needs_quotes) {
            return value;
        }

        std::string escaped;
        escaped.reserve(value.size() + 2);
        escaped.push_back('"');
        for (std::string::const_iterator it = value.begin(); it != value.end(); ++it) {
            if (*it == '"') {
                escaped.push_back('"');
            }
            escaped.push_back(*it);
        }
        escaped.push_back('"');
        return escaped;
    }

    mutable std::mutex mutex_;
    ThreadDataMap thread_data_;
};

inline Timer& default_timer()
{
    static Timer timer;
    return timer;
}

class ScopedTimer {
public:
    explicit ScopedTimer(const std::string& key)
        : timer_(&default_timer()),
          key_(key),
          active_(true)
    {
        timer_->start(key_);
    }

    ScopedTimer(Timer& timer, const std::string& key)
        : timer_(&timer),
          key_(key),
          active_(true)
    {
        timer_->start(key_);
    }

    ~ScopedTimer()
    {
        stop();
    }

    bool stop()
    {
        if (!active_) {
            return false;
        }

        active_ = false;
        return timer_->stop(key_);
    }

private:
    ScopedTimer(const ScopedTimer&);
    ScopedTimer& operator=(const ScopedTimer&);

    Timer* timer_;
    std::string key_;
    bool active_;
};

}  // namespace supertime

#endif  // SUPERTIME_TIMER_HPP
