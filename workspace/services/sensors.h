#ifndef SENSORS_H
#define SENSORS_H

#define SHM_NAME "/sensors_shm"

struct sensors_data {
  uint32_t light_raw;
  uint64_t light_timestamp;
  int light_valid;

  uint32_t fm_count;
  uint64_t fm_timestamp;
  int fm_valid;
};

#endif
