package io.github.n3tk0.loraota

/** Gives the shared code ([Txt]) the app's string ids. Called at every start (activity, service); cheap and idempotent. */
fun bindTxt() {
    Txt.err_after_restart = R.string.err_after_restart
    Txt.err_air_too_small = R.string.err_air_too_small
    Txt.err_backup_failed = R.string.err_backup_failed
    Txt.err_dropped = R.string.err_dropped
    Txt.err_end_lost = R.string.err_end_lost
    Txt.err_lost = R.string.err_lost
    Txt.err_no_answer = R.string.err_no_answer
    Txt.err_no_progress = R.string.err_no_progress
    Txt.err_no_side = R.string.err_no_side
    Txt.err_not_started = R.string.err_not_started
    Txt.err_old_still_runs = R.string.err_old_still_runs
    Txt.err_paused = R.string.err_paused
    Txt.err_rescue_not_in_place = R.string.err_rescue_not_in_place
    Txt.err_side_channel = R.string.err_side_channel
    Txt.st_bad_arg = R.string.st_bad_arg
    Txt.st_bad_image = R.string.st_bad_image
    Txt.st_busy = R.string.st_busy
    Txt.st_disabled = R.string.st_disabled
    Txt.st_flash = R.string.st_flash
    Txt.st_hash = R.string.st_hash
    Txt.st_low_battery = R.string.st_low_battery
    Txt.st_no_ram = R.string.st_no_ram
    Txt.st_not_direct = R.string.st_not_direct
    Txt.st_old_image = R.string.st_old_image
    Txt.st_patch = R.string.st_patch
    Txt.st_state = R.string.st_state
    Txt.st_too_big = R.string.st_too_big
    Txt.st_unknown = R.string.st_unknown
    Txt.st_unsupported = R.string.st_unsupported
}
