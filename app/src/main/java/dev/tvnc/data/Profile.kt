package dev.tvnc.data

import java.util.UUID

data class Profile(
    val id: String = UUID.randomUUID().toString(),
    val name: String,
    val host: String,
    val port: Int = 5901,
    val password: String = "",
    val touchpad: Boolean = false,
) {
    companion object {
        const val TERMUX_ID = "termux-local"
        fun termux() = Profile(id = TERMUX_ID, name = "Termux (localhost:5901)", host = "localhost", port = 5901)
    }
}
