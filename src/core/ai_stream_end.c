/* src/core/ai_stream_end.c -- see ai_stream_end.h. */
#include "ai_stream_end.h"
#include "json_parser.h"

#include <string.h>

static int has_text(JsonNode *obj, const char *key)
{
    const char *s = (obj && obj->type == JSON_OBJECT) ? json_obj_str(obj, key) : NULL;
    return s && s[0];
}

int ai_stream_line_is_end(const char *json)
{
    if (!json) return 0;
    if (strncmp(json, "[DONE]", 6) == 0) return 1;
    /* parse only a line that can be an end */
    if (!strstr(json, "finish_reason") && !strstr(json, "stop_reason") &&
        !strstr(json, "message_stop"))
        return 0;
    JsonNode *root = json_parse(json);
    if (!root) return 0;
    int end = 0;
    if (root->type == JSON_OBJECT) {
        const char *type = json_obj_str(root, "type");
        if (type && strcmp(type, "message_stop") == 0)
            end = 1;
        else if (type && strcmp(type, "message_delta") == 0)
            end = has_text(json_obj_get(root, "delta"), "stop_reason");
        JsonNode *choices = json_obj_get(root, "choices");
        if (!end && choices && choices->type == JSON_ARRAY) {
            for (size_t i = 0; !end && i < vec_size(&choices->as.arr); i++)
                end = has_text((JsonNode *)vec_get(&choices->as.arr, i),
                               "finish_reason");
        }
    }
    json_free(root);
    return end;
}

AiRoundEnd ai_stream_round_end(int rc, int status, int saw_end)
{
    if (status < 200 || status >= 300) return AI_ROUND_FAILED;
    if (!saw_end) return AI_ROUND_LOST;
    return rc ? AI_ROUND_OK_READ_FAILED : AI_ROUND_OK;
}
