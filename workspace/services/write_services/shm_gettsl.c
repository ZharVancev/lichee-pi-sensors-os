#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define IIO_FILE_PATH "/sys/bus/iio/devices/iio:device0/in_illuminance0_raw"
#define SHM_NAME "/tsl2591_shm"
#define SHM_SIZE sizeof(struct sensor_data)

// Структура данных, которая будет лежать в shared memory
struct sensor_data {
  uint32_t raw_light;
  uint64_t timestamp;
  int is_valid;
};

int main() {
  // Создаем или открываем область shared memory
  int shm_fd = shm_open(SHM_NAME, O_CREAT | O_RDWR, 0666);
  if (shm_fd == -1) {
    perror("shm_open failed");
    return 1;
  }

  // Задаем размер памяти
  if (ftruncate(shm_fd, SHM_SIZE) == -1) {
    perror("ftruncate failed");
    return 1;
  }

  // Мапим память в адресное пространство процесса
  struct sensor_data *shm_ptr =
      mmap(0, SHM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, shm_fd, 0);
  if (shm_ptr == MAP_FAILED) {
    perror("mmap failed");
    return 1;
  }

  printf("Daemon started. Writing sensor data to shared memory: %s\n",
         SHM_NAME);

  // Главный цикл опроса датчика
  while (1) {
    int fd = open(IIO_FILE_PATH, O_RDONLY);
    if (fd < 0) {
      // Если датчик недоступен или драйвер не загружен
      shm_ptr->is_valid = 0;
    } else {
      char buffer[32];
      int bytes_read = read(fd, buffer, sizeof(buffer) - 1);
      if (bytes_read > 0) {
        buffer[bytes_read] = '\0'; // Завершаем строку

        // Превращаем прочитанную из файла текстовую строку в число
        shm_ptr->raw_light = (uint32_t)atoi(buffer);
        shm_ptr->timestamp = (uint64_t)time(NULL);
        shm_ptr->is_valid = 1;
      } else {
        shm_ptr->is_valid = 0;
      }
      close(fd); // закрываем дескриптор файла
    }

    sleep(1);
  }

  // Чистка
  munmap(shm_ptr, SHM_SIZE);
  close(shm_fd);
  return 0;
}
