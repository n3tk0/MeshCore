package io.github.n3tk0.loraota.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.Composable

/** The Health page is shared with the Windows program (:ui HealthScreen); here with the diagnose card and Android's file picker. */
@Composable
fun HealthScreen(vm: AppViewModel) {
    val createCsv = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("text/csv")) { uri ->
        val pending = vm.pendingCsvExport
        vm.pendingCsvExport = null
        if (uri != null && pending != null) {
            val (s, label, unit) = pending
            vm.exportHistoryCsv(s, label, unit, uri)
        }
    }
    HealthScreen(vm as HealthUi, diagnose = { DiagnoseCard(vm.diag) }, exportCsv = { s, label, unit, name ->
        vm.pendingCsvExport = Triple(s, label, unit)
        createCsv.launch(name)
    })
}
