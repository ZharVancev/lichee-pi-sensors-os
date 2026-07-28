#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define SHM_NAME "/tsl2591_shm"
#define SHM_SIZE sizeof(struct sensor_data)

struct sensor_data {
  uint32_t raw_light;
  uint64_t timestamp;
  int is_valid;
};

int main() {
  // Открываем shared memory
  int shm_fd = shm_open(SHM_NAME, O_RDONLY, 0666);
  if (shm_fd == -1) {
    perror("shm_open failed (is daemon running?)");
    return 1;
  }

  // Мапим память
  struct sensor_data *shm_ptr =
      mmap(0, SHM_SIZE, PROT_READ, MAP_SHARED, shm_fd, 0);
  if (shm_ptr == MAP_FAILED) {
    perror("mmap failed");
    close(shm_fd);
    return 1;
  }

  printf(
      "OLED Display client started. Updating screen from shared memory...\n");

  // Инициализируем экран
  system("./ssd1306_bin -I 128x64 -n 0");

  uint32_t last_displayed_light =
      0xFFFFFFFF; // Если значение не изменилось, экран не трогаем

  while (1) {
    if (shm_ptr->is_valid) {
      // Если значение изменилось, выводим на экран
      if (shm_ptr->raw_light != last_displayed_light) {
        last_displayed_light = shm_ptr->raw_light;

        char cmd_buffer[128];
        char text_buffer[32];

        // Форматируем строку с данными
        snprintf(text_buffer, sizeof(text_buffer), "TSL2591: %u Lux",
                 shm_ptr->raw_light);

        // Очищаем дисплей и выводим новый текст
        snprintf(cmd_buffer, sizeof(cmd_buffer),
                 "./ssd1306_bin -I 128x64 -n 0 -c && ./ssd1306_bin -I 128x64 "
                 "-n 0 -l \"%s\"",
                 text_buffer);

        // Выполняем системную команду вызова бинарника OLED
        system(cmd_buffer);
      }
    } else {
      // Если данные невалидны, выводим ошибку на дисплей
      system("./ssd1306_bin -c0 && ./ssd1306_bin -l \"Sensor Error\"");
    }

    // Проверяем новые данные каждые 500мс
    usleep(500000);
  }

  munmap(shm_ptr, SHM_SIZE);
  close(shm_fd);
  return 0;
}
