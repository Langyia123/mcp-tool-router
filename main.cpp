#include <iostream>
#include <string>
#include <vector>
#include <unordered_map>
#include <functional>
#include <chrono>
#include <thread>
#include <mutex>
#include <future>
#include <stdexcept>
#include <memory>

using namespace std;

struct ToolProvider {
    string name; //Identifies the provider.
    string capability; //Describes what the provider can do.
    function<string(const string&)> execute; //Stores the function that processes a request and returns a response.
    //Using std::function allows different providers to have different implementations while exposing the same interface.
};

class ToolRegistry {
    private:
        unordered_map<string, vector<ToolProvider>> providers;
    
    public:
        void registerTool(const ToolProvider& tool) {
            providers[tool.capability].push_back(tool);
        }
    
        const vector<ToolProvider>& discover(
            const string& capability) const {
    
            auto it = providers.find(capability);
    
            if (it == providers.end()) {
                throw runtime_error("Capability not found");
            }
    
            return it->second;
        }
    };

class CircuitBreaker { //blocks requests to a provider after three consecutive failures
    private:
        int failures = 0;
        int threshold = 3;
        bool opened = false;
    
        chrono::steady_clock::time_point openedAt;
        chrono::seconds cooldown{5};
    
        mutex mtx;
    
    public:
        bool allowRequest() {
            lock_guard<mutex> lock(mtx);
    
            if (!opened) {
                return true;
            }
    
            auto elapsed = chrono::steady_clock::now() - openedAt;
    
            if (elapsed >= cooldown) {
                opened = false;
                failures = 0;
                return true;
            }
    
            return false;
        }
    
        void recordSuccess() {
            lock_guard<mutex> lock(mtx);
    
            failures = 0;
            opened = false;
        }
    
        void recordFailure() {
            lock_guard<mutex> lock(mtx);
    
            failures++;
    
            if (failures >= threshold) {
                opened = true;
                openedAt = chrono::steady_clock::now();
            }
        }
    };

class Metrics {
    private:
        int totalRequests = 0;
        int successfulRequests = 0;
        int failedRequests = 0;
        int retries = 0;
        int fallbacks = 0;
    
        double totalLatency = 0;
    
        mutex mtx;
    
    public:
        void recordRequest(bool success, double latency) {
            lock_guard<mutex> lock(mtx);
    
            totalRequests++;
            totalLatency += latency;
    
            if (success) {
                successfulRequests++;
            } else {
                failedRequests++;
            }
        }
    
        void recordRetry() {
            lock_guard<mutex> lock(mtx);
            retries++;
        }
    
        void recordFallback() {
            lock_guard<mutex> lock(mtx);
            fallbacks++;
        }
    
        void print() {
            lock_guard<mutex> lock(mtx);
    
            cout << "\n===== METRICS =====\n";
            cout << "Total requests: " << totalRequests << endl;
            cout << "Successful: " << successfulRequests << endl;
            cout << "Failed: " << failedRequests << endl;
            cout << "Retries: " << retries << endl;
            cout << "Fallbacks: " << fallbacks << endl;
    
            if (totalRequests > 0) {
                cout << "Average latency: "
                        << totalLatency / totalRequests
                        << " ms\n";
    
                cout << "Failure rate: "
                        << 100.0 * failedRequests / totalRequests
                        << "%\n";
            }
        }
    };
    
class Logger {
private:
    mutex mtx;

public:
    void log(const string& message) {
        lock_guard<mutex> lock(mtx);
        cout << message << endl;
    }
};

class Router {
    private:
        const ToolRegistry& registry;
    
        unordered_map<string, shared_ptr<CircuitBreaker>> breakers;
    
        mutex breakerMutex;
    
        Metrics metrics;
        Logger logger;
    
        int maxRetries = 2;
    
        shared_ptr<CircuitBreaker> getBreaker(
            const string& name) {
    
            lock_guard<mutex> lock(breakerMutex);
    
            if (breakers.find(name) == breakers.end()) {
                breakers[name] = make_shared<CircuitBreaker>();
            }
    
            return breakers.at(name);
        }
    
    public:
        explicit Router(const ToolRegistry& reg)
            : registry(reg) {}
    
        string route(
            const string& capability,
            const string& input) {
    
            auto start = chrono::steady_clock::now();
    
            auto recordResult = [&](bool success) {
                auto end = chrono::steady_clock::now();
    
                double latency =
                    chrono::duration<double, milli>(
                        end - start
                    ).count();
    
                metrics.recordRequest(success, latency);
            };
    
            try {
                logger.log("[REQUEST] " + capability + ": " + input);
    
                const auto& providers =
                    registry.discover(capability);
    
                for (size_t i = 0; i < providers.size(); i++) {
    
                    const auto& provider = providers[i];
    
                    auto breaker = getBreaker(provider.name);
    
                    if (!breaker->allowRequest()) {
                        logger.log(
                            "[CIRCUIT OPEN] " + provider.name
                        );
                        continue;
                    }
    
                    if (i > 0) {
                        metrics.recordFallback();
    
                        logger.log(
                            "[FALLBACK] " + provider.name
                        );
                    }
    
                    for (int attempt = 0;
                            attempt <= maxRetries;
                            attempt++) {
    
                        if (!breaker->allowRequest()) {
                            break;
                        }
    
                        if (attempt > 0) {
                            metrics.recordRetry();
    
                            logger.log(
                                "[RETRY] " + provider.name
                            );
                        }
    
                        try {
                            string result =
                                provider.execute(input);
    
                            breaker->recordSuccess();
    
                            logger.log(
                                "[SUCCESS] " + provider.name
                            );
    
                            recordResult(true);
    
                            return result;
    
                        } catch (const exception& e) {
    
                            breaker->recordFailure();
    
                            logger.log(
                                "[ERROR] " + provider.name
                                + ": " + e.what()
                            );
                        }
                    }
                }
    
                throw runtime_error(
                    "All providers failed or unavailable"
                );
    
            } catch (...) {
                recordResult(false);
                throw;
            }
        }
    
        void printMetrics() {
            metrics.print();
        }
    };

int main() {
    ToolRegistry registry;

    registry.registerTool({
        "PrimarySearch",
        "search",
        [](const string& query) -> string {
            throw runtime_error("Server unavailable");
        }
    });

    registry.registerTool({
        "BackupSearch",
        "search",
        [](const string& query) {
            this_thread::sleep_for(
                chrono::milliseconds(10)
            );

            return "Search results for: " + query;
        }
    });

    registry.registerTool({
        "TextProcessor",
        "text",
        [](const string& input) {
            return "Processed: " + input;
        }
    });

    Router router(registry);

    // Test retries and fallback
    cout << router.route("search", "C++") << endl;

    // Test circuit breaker
    cout << router.route("search", "Trading") << endl;

    // Test concurrent requests
    vector<future<string>> tasks;

    for (int i = 0; i < 5; i++) {

        tasks.push_back(
            async(launch::async, [&router, i]() {

                return router.route(
                    "text",
                    "Request " + to_string(i)
                );
            })
        );
    }

    for (auto& task : tasks) {
        cout << task.get() << endl;
    }

    // Test unsupported capability
    try {
        router.route("unknown", "test");

    } catch (const exception& e) {
        cout << "[FAILED] " << e.what() << endl;
    }

    router.printMetrics();

    return 0;
}