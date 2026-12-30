# Картата за microSD

Прави един файл за цяла България: гори, води, контурни линии, пътеки и пътища, места, имена за търсене и мрежата за търсене на път.

```
pip install duckdb shapely numpy numba scipy contourpy
./fetch.sh work                         # около 1 GB: Overture Maps (данни на OpenStreetMap) и височини SRTM
export L2MAP_WORK=work
python3 gen_map.py && python3 gen_graph.py && python3 gen_file.py bulgaria.l2m 20261216
```

`gen_file.py out.l2m 20261216 42.555,23.26,42.63,23.32` прави малко парче; такова е `sim/data/vitosha.l2m.gz` за тестовете.

`python3 gen_heights.py bulgaria.l2h` прави файла с височините от същите данни (17,6 MB); форматът му е описан в `core/Heights.h`.

Приложението „MeshCore Сервиз“ изрязва от двата файла район на самия телефон (`tools/MapArea.kt` в n3tk0/MeshCore): при промяна на формата се променя и там.

Форматът е описан в `gen_file.py`, а четенето е в `core/MapFile.h`: променят се заедно.

**Лиценз на данните:** ODbL. При разпространение на файла се пише „© OpenStreetMap, Overture Maps Foundation“ и той остава под ODbL. Екранът „За картата“ го показва.
