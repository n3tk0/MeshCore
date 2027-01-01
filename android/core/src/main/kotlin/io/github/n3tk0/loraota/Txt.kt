package io.github.n3tk0.loraota

/**
 * The texts the shared code gives back (errors, OTA states), as ids of the platform's string table. Android sets
 * them to its R.string ids at start (bindTxt() in the app); the Windows program to its own table. Not set = 0.
 */
object Txt {
    @JvmField var err_after_restart = 0
    @JvmField var err_air_too_small = 0
    @JvmField var err_backup_failed = 0
    @JvmField var err_dropped = 0
    @JvmField var err_end_lost = 0
    @JvmField var err_lost = 0
    @JvmField var err_no_answer = 0
    @JvmField var err_no_progress = 0
    @JvmField var err_no_side = 0
    @JvmField var err_not_started = 0
    @JvmField var err_old_still_runs = 0
    @JvmField var err_paused = 0
    @JvmField var err_rescue_not_in_place = 0
    @JvmField var err_side_channel = 0
    @JvmField var st_bad_arg = 0
    @JvmField var st_bad_image = 0
    @JvmField var st_busy = 0
    @JvmField var st_disabled = 0
    @JvmField var st_flash = 0
    @JvmField var st_hash = 0
    @JvmField var st_low_battery = 0
    @JvmField var st_no_ram = 0
    @JvmField var st_not_direct = 0
    @JvmField var st_old_image = 0
    @JvmField var st_patch = 0
    @JvmField var st_state = 0
    @JvmField var st_too_big = 0
    @JvmField var st_unknown = 0
    @JvmField var st_unsupported = 0
}
