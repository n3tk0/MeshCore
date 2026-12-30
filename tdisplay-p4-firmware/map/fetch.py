# SPDX-License-Identifier: GPL-3.0-only
"""Overture Maps (public S3, no account) -> parquet files with only the columns the map needs."""
import sys
import duckdb

out, release, what = sys.argv[1], sys.argv[2], sys.argv[3:]
c = duckdb.connect()
c.execute("install httpfs; load httpfs; install spatial; load spatial; set s3_region='us-west-2'; set threads=8; set memory_limit='4GB'")
BOX = "bbox.xmin < 28.75 and bbox.xmax > 22.3 and bbox.ymin < 44.27 and bbox.ymax > 41.2"


def src(theme, kind):
    return f"read_parquet('s3://overturemaps-us-west-2/release/{release}/theme={theme}/type={kind}/*')"


G = "st_aswkb(geometry) g"
Q = {
    "bg": f"select {G} from {src('divisions', 'division_area')} where country='BG' and subtype='country' and class='land'",
    "div": f"select subtype,class,names.primary n,population p,{G} from {src('divisions', 'division')} where {BOX} and country='BG'",
    "seg": f"select subtype,class,subclass,names.primary n,connectors,access_restrictions a,road_surface s,road_flags f,routes r,speed_limits v,{G} from {src('transportation', 'segment')} where {BOX}",
    "infra": f"select subtype,class,names.primary n,{G} from {src('base', 'infrastructure')} where {BOX}",
    "land": f"select subtype,class,names.primary n,elevation e,{G} from {src('base', 'land')} where {BOX}",
    "use": f"select subtype,class,names.primary n,{G} from {src('base', 'land_use')} where {BOX}",
    "cover": f"select subtype,cartography ct,{G} from {src('base', 'land_cover')} where {BOX}",
    "water": f"select subtype,class,names.primary n,is_intermittent im,{G} from {src('base', 'water')} where {BOX}",
    "place": f"select names.primary n,basic_category b,confidence k,{G} from {src('places', 'place')} where {BOX}",
    "build": f"select subtype,class,names.primary n,st_aswkb(st_centroid(geometry)) g from {src('buildings', 'building')} where {BOX} and "
             "(names.primary is not null or class in ('hut','cabin','chapel','church','monastery'))",
}
for t in what:
    c.execute(f"copy ({Q[t]}) to '{out}/{t}.parquet' (format parquet)")
    print(t, c.execute(f"select count(*) from '{out}/{t}.parquet'").fetchone()[0], flush=True)
