package dev.tvnc.data

import android.content.Context
import org.json.JSONArray
import org.json.JSONObject

/** Guarda os perfis de conexão em SharedPreferences (JSON). A senha vai criptografada. */
class ProfileStore(context: Context) {
    private val sp = context.getSharedPreferences("profiles", Context.MODE_PRIVATE)

    fun load(): List<Profile> {
        if (!sp.getBoolean("seeded", false)) {
            saveAll(listOf(Profile.termux()))
            sp.edit().putBoolean("seeded", true).apply()
        }
        val arr = try {
            JSONArray(sp.getString("items", "[]") ?: "[]")
        } catch (e: Exception) {
            JSONArray()
        }
        val list = ArrayList<Profile>()
        for (i in 0 until arr.length()) {
            val o = arr.optJSONObject(i) ?: continue
            list.add(
                Profile(
                    id = o.optString("id"),
                    name = o.optString("name"),
                    host = o.optString("host"),
                    port = o.optInt("port", 5901),
                    password = SecretBox.decrypt(o.optString("pw")),
                    touchpad = o.optBoolean("touchpad", false),
                )
            )
        }
        return list
    }

    private fun saveAll(list: List<Profile>) {
        val arr = JSONArray()
        for (p in list) {
            arr.put(
                JSONObject()
                    .put("id", p.id)
                    .put("name", p.name)
                    .put("host", p.host)
                    .put("port", p.port)
                    .put("pw", SecretBox.encrypt(p.password))
                    .put("touchpad", p.touchpad)
            )
        }
        sp.edit().putString("items", arr.toString()).apply()
    }

    fun upsert(p: Profile) {
        val list = load().toMutableList()
        val idx = list.indexOfFirst { it.id == p.id }
        if (idx >= 0) list[idx] = p else list.add(p)
        saveAll(list)
    }

    fun remove(id: String) {
        saveAll(load().filterNot { it.id == id })
    }
}
