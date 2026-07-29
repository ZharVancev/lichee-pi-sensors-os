#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "../sensors.h"

int main() {
  /* Открываем общую shared memory */
  int shm_fd = shm_open(SHM_NAME, O_RDONLY, 0666);
  if (shm_fd == -1) {
    perror("shm_open failed (are daemons running?)");
    return 1;
  }

  /* Мапим память */
  struct sensors_data *shm =
      mmap(0, sizeof(struct sensors_data), PROT_READ, MAP_SHARED, shm_fd, 0);
  if (shm == MAP_FAILED) {
    perror("mmap failed");
    close(shm_fd);
    return 1;
  }

  printf("OLED client started. Reading TSL + TEA...\n");

  /* Инициализация экрана */
  system("ssd1306_bin -I 128x64 -n 0");

  /* Предыдущие значения для сравнения */
  uint32_t last_light = 0xFFFFFFFF;
  uint32_t last_fm = 0xFFFFFFFF;

  while (1) {
    /* Читаем данные в локальные переменные */
    uint32_t cur_light = shm->light_raw;
    uint32_t cur_fm = shm->fm_count;
    int light_ok = shm->light_valid;
    int fm_ok = shm->fm_valid;

    /* Проверяем, изменилось ли что-то */
    int needs_update = 0;

    if (light_ok && cur_light != last_light) {
      last_light = cur_light;
      needs_update = 1;
    }
    if (fm_ok && cur_fm != last_fm) {
      last_fm = cur_fm;
      needs_update = 1;
    }
    if (!light_ok || !fm_ok)
      needs_update = 1;

    if (needs_update) {
      char line1[32];
      char line2[32];

      /* Формируем строки */
      if (light_ok)
        snprintf(line1, sizeof(line1), "TSL2591X:%u Lux", cur_light);
      else
        snprintf(line1, sizeof(line1), "TSL2591X:--");

      if (fm_ok)
        snprintf(line2, sizeof(line2), "TEA5767:%u stations", cur_fm);
      else
        snprintf(line2, sizeof(line2), "TEA5767:--");

      char cmd[256];
      snprintf(cmd, sizeof(cmd),
               "ssd1306_bin -I 128x64 -n 0 -c && "
               "ssd1306_bin -I 128x64 -n 0 -m \"%s\\n%s\"",
               line1, line2);
      system(cmd);
    }

    usleep(500000); /* 500 мс */
  }

  munmap(shm, sizeof(struct sensors_data));
  close(shm_fd);
  return 0;
}
