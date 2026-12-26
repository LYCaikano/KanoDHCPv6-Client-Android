package li.lyc.dhcpv6.util

/**
 * Zero-dependency RFC 8259 JSON parser & serializer so protocol/IPC logic runs identically
 * on Android runtime and local JVM JUnit tests without Android framework stubs.
 */
sealed interface JsonVal {
    data class Obj(val entries: Map<String, JsonVal>) : JsonVal {
        fun string(key: String, default: String = ""): String =
            (entries[key] as? Str)?.value ?: default

        fun stringOrNull(key: String): String? =
            (entries[key] as? Str)?.value

        fun bool(key: String, default: Boolean = false): Boolean =
            (entries[key] as? Bool)?.value ?: default

        fun long(key: String, default: Long = 0L): Long =
            (entries[key] as? Num)?.value?.toLong() ?: default

        fun int(key: String, default: Int = 0): Int =
            (entries[key] as? Num)?.value?.toInt() ?: default

        fun obj(key: String): Obj? = entries[key] as? Obj
        fun arr(key: String): Arr? = entries[key] as? Arr
    }

    data class Arr(val items: List<JsonVal>) : JsonVal
    data class Str(val value: String) : JsonVal
    data class Num(val value: Double) : JsonVal
    data class Bool(val value: Boolean) : JsonVal
    data object Null : JsonVal
}

object JsonCodec {
    fun escape(raw: String): String = buildString(raw.length + 8) {
        for (ch in raw) {
            when (ch) {
                '"' -> append("\\\"")
                '\\' -> append("\\\\")
                '\b' -> append("\\b")
                '\u000C' -> append("\\f")
                '\n' -> append("\\n")
                '\r' -> append("\\r")
                '\t' -> append("\\t")
                else -> if (ch.code < 0x20) {
                    append("\\u%04x".format(ch.code))
                } else {
                    append(ch)
                }
            }
        }
    }

    fun buildFlatObject(pairs: List<Pair<String, Any?>>): String = buildString {
        append('{')
        var first = true
        for ((k, v) in pairs) {
            if (v == null) continue
            if (!first) append(',')
            first = false
            append('"').append(escape(k)).append("\":")
            when (v) {
                is String -> append('"').append(escape(v)).append('"')
                is Boolean -> append(if (v) "true" else "false")
                is Number -> append(v.toString())
                else -> append('"').append(escape(v.toString())).append('"')
            }
        }
        append('}')
    }

    fun parseObject(text: String): JsonVal.Obj? =
        Parser(text).parseRoot() as? JsonVal.Obj

    private class Parser(private val src: String) {
        private var pos = 0

        fun parseRoot(): JsonVal? {
            skipWs()
            if (pos >= src.length) return null
            return parseValue()
        }

        private fun skipWs() {
            while (pos < src.length && src[pos].isWhitespace()) pos++
        }

        private fun parseValue(): JsonVal? {
            skipWs()
            if (pos >= src.length) return null
            return when (src[pos]) {
                '{' -> parseObj()
                '[' -> parseArr()
                '"' -> parseStr()?.let(JsonVal::Str)
                't' -> if (src.startsWith("true", pos)) { pos += 4; JsonVal.Bool(true) } else null
                'f' -> if (src.startsWith("false", pos)) { pos += 5; JsonVal.Bool(false) } else null
                'n' -> if (src.startsWith("null", pos)) { pos += 4; JsonVal.Null } else null
                '-', in '0'..'9' -> parseNum()
                else -> null
            }
        }

        private fun parseObj(): JsonVal.Obj? {
            if (src[pos] != '{') return null
            pos++
            val map = LinkedHashMap<String, JsonVal>()
            skipWs()
            if (pos < src.length && src[pos] == '}') {
                pos++
                return JsonVal.Obj(map)
            }
            while (pos < src.length) {
                skipWs()
                val key = parseStr() ?: return null
                skipWs()
                if (pos >= src.length || src[pos] != ':') return null
                pos++
                val value = parseValue() ?: return null
                map[key] = value
                skipWs()
                if (pos >= src.length) return null
                when (src[pos]) {
                    ',' -> pos++
                    '}' -> {
                        pos++
                        return JsonVal.Obj(map)
                    }
                    else -> return null
                }
            }
            return null
        }

        private fun parseArr(): JsonVal.Arr? {
            if (src[pos] != '[') return null
            pos++
            val list = ArrayList<JsonVal>()
            skipWs()
            if (pos < src.length && src[pos] == ']') {
                pos++
                return JsonVal.Arr(list)
            }
            while (pos < src.length) {
                val item = parseValue() ?: return null
                list.add(item)
                skipWs()
                if (pos >= src.length) return null
                when (src[pos]) {
                    ',' -> pos++
                    ']' -> {
                        pos++
                        return JsonVal.Arr(list)
                    }
                    else -> return null
                }
            }
            return null
        }

        private fun parseStr(): String? {
            if (pos >= src.length || src[pos] != '"') return null
            pos++
            val sb = StringBuilder()
            while (pos < src.length) {
                val c = src[pos++]
                if (c == '"') return sb.toString()
                if (c == '\\') {
                    if (pos >= src.length) return null
                    when (val esc = src[pos++]) {
                        '"', '\\', '/' -> sb.append(esc)
                        'b' -> sb.append('\b')
                        'f' -> sb.append('\u000C')
                        'n' -> sb.append('\n')
                        'r' -> sb.append('\r')
                        't' -> sb.append('\t')
                        'u' -> {
                            if (pos + 4 > src.length) return null
                            val code = src.substring(pos, pos + 4).toIntOrNull(16) ?: return null
                            sb.append(code.toChar())
                            pos += 4
                        }
                        else -> sb.append(esc)
                    }
                } else {
                    sb.append(c)
                }
            }
            return null
        }

        private fun parseNum(): JsonVal.Num? {
            val start = pos
            if (pos < src.length && src[pos] == '-') pos++
            while (pos < src.length && (src[pos].isDigit() || src[pos] in ".eE+-")) pos++
            val num = src.substring(start, pos).toDoubleOrNull() ?: return null
            return JsonVal.Num(num)
        }
    }
}
