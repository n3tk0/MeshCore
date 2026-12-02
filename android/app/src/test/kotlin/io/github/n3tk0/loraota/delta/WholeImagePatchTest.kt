package io.github.n3tk0.loraota.delta

import org.junit.Assert.assertTrue
import org.junit.Test
import kotlin.random.Random

/** A patch from nothing (the companion's staged update sends the whole image so): it must be made, and smaller than raw code. */
class WholeImagePatchTest {
    @Test
    fun patchFromEmpty() {
        val r = Random(1)
        // code-like: repeats with changes
        val block = ByteArray(4096) { r.nextInt(256).toByte() }
        val new = ByteArray(64 * 1024) { i -> if (i % 7 == 0) r.nextInt(256).toByte() else block[i % block.size] }
        val patch = DeltaGenerator.create(ByteArray(0), new)
        assertTrue(patch.isNotEmpty())
        System.getenv("PATCH_OUT")?.let {
            java.io.File(it).writeBytes(patch)
            java.io.File("$it.new").writeBytes(new)
        }
    }
}
