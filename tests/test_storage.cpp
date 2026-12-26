#include <cassert>
#include "storage.hpp"


void test_fifo_eviction()
{
    clear_telemetry_csv();

    // Max capacity of 3 records
    int max_storage = 3;
    save_telemetry_csv(1, 1000, "speed", 10.0, max_storage);
    save_telemetry_csv(2, 2000, "rpm", 2000.0, max_storage);
    save_telemetry_csv(3, 3000, "coolantTemp", 80.0, max_storage);
    assert(count_csv_records() == 3);

    // Saving 4th record must evict ID 1
    save_telemetry_csv(4, 4000, "speed", 0.0, max_storage);
    assert(count_csv_records() == 3);

    // Verify oldest ID 1 was evicted and remaining are 2, 3, 4
    auto result = get_data_to_publish(10);
    assert(result.data.size() == 3);
    assert(result.first_id == 2);
    assert(result.last_id == 4);
    assert(result.data[0].id == 2);
    assert(result.data[0].metric == "rpm");
    assert(result.data[0].value == 2000.0);
    assert(result.data[1].id == 3);
    assert(result.data[1].metric == "coolantTemp");
    assert(result.data[1].value == 80.0);
    assert(result.data[2].id == 4);
    assert(result.data[2].metric == "speed");
    assert(result.data[2].value == 0.0);

    clear_telemetry_csv();
}

void test_chunk_publish_and_remove()
{
    clear_telemetry_csv();

    for (int i = 1; i <= 5; ++i)
    {
        save_telemetry_csv(i, i * 1000, "speed", 50.0, 10);
    }
    assert(count_csv_records() == 5);
    assert(get_max_id() == 5);

    // Retrieve chunk of 3 records
    auto result = get_data_to_publish(3);
    assert(result.data.size() == 3);
    assert(result.first_id == 1);
    assert(result.last_id == 3);

    // Remove the 3 sent records
    const bool removed = remove_sent_data(result.first_id, result.last_id);
    assert(removed);
    assert(count_csv_records() == 2);

    // Remaining records must be 4 and 5
    auto remaining_result = get_data_to_publish(10);
    assert(remaining_result.data.size() == 2);
    assert(remaining_result.data[0].id == 4);
    assert(remaining_result.data[1].id == 5);

    clear_telemetry_csv();
}

int main()
{
    init_storage(":memory:");
    test_fifo_eviction();
    test_chunk_publish_and_remove();
    close_storage();

    return 0;
}
