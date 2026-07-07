#ifndef SUPERTIME_TIMER_HPP
#define SUPERTIME_TIMER_HPP

#include <chrono>
#include <cstdint>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <ostream>
#include <sstream>
#include <string>
#include <thread>

namespace supertime {

class Timer {
public:
    typedef std::chrono::steady_clock clock_type;

    struct Record {
        std::uint64_t count;
        std::uint64_t total_ns;
        std::uint64_t min_ns;
        std::uint64_t max_ns;

        Record()
            : count(0),
              total_ns(0),
              min_ns(std::numeric_limits<std::uint64_t>::max()),
              max_ns(0) {}
    };

    void start(const std::string& key)
    {
        const EntryId id = make_entry_id(key);
        const clock_type::time_point now = clock_type::now();

        std::lock_guard<std::mutex> lock(mutex_);
        active_[id] = now;
    }

    bool stop(const std::string& key)
    {
        const EntryId id = make_entry_id(key);
        const clock_type::time_point now = clock_type::now();

        std::lock_guard<std::mutex> lock(mutex_);

        typename ActiveMap::iterator active_it = active_.find(id);
        if (active_it == active_.end()) {
            return false;
        }

        const std::uint64_t elapsed_ns = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(now - active_it->second).count());
        active_.erase(active_it);

        Record& record = records_[id];
        ++record.count;
        record.total_ns += elapsed_ns;
        if (elapsed_ns < record.min_ns) {
            record.min_ns = elapsed_ns;
        }
        if (elapsed_ns > record.max_ns) {
            record.max_ns = elapsed_ns;
        }

        return true;
    }

    void reset()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        active_.clear();
        records_.clear();
    }

    void write_csv(std::ostream& output) const
    {
        std::lock_guard<std::mutex> lock(mutex_);

        output << "thread_id,key,count,total_ns,min_ns,max_ns,avg_ns,total_ms,avg_ms\n";
        for (typename RecordMap::const_iterator it = records_.begin(); it != records_.end(); ++it) {
            const EntryId& id = it->first;
            const Record& record = it->second;
            const std::uint64_t min_ns = record.count == 0 ? 0 : record.min_ns;
            const std::uint64_t avg_ns = record.count == 0 ? 0 : record.total_ns / record.count;

            output << csv_escape(id.thread_id) << ','
                   << csv_escape(id.key) << ','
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
    struct EntryId {
        std::string thread_id;
        std::string key;

        bool operator<(const EntryId& other) const
        {
            if (thread_id < other.thread_id) {
                return true;
            }
            if (other.thread_id < thread_id) {
                return false;
            }
            return key < other.key;
        }
    };

    typedef std::map<EntryId, clock_type::time_point> ActiveMap;
    typedef std::map<EntryId, Record> RecordMap;

    static EntryId make_entry_id(const std::string& key)
    {
        EntryId id;
        id.thread_id = current_thread_id();
        id.key = key;
        return id;
    }

    static std::string current_thread_id()
    {
        std::ostringstream stream;
        stream << std::this_thread::get_id();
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
    ActiveMap active_;
    RecordMap records_;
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
