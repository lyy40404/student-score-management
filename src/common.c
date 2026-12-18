#include "common.h"

const char *status_text(Status st)
{
    switch (st) {
    case STATUS_OK:            return "成功";
    case STATUS_ERR_INVALID:   return "输入不合法";
    case STATUS_ERR_NOT_FOUND: return "记录不存在";
    case STATUS_ERR_DUPLICATE: return "记录重复";
    case STATUS_ERR_FULL:      return "容量已满";
    case STATUS_ERR_IO:        return "文件读写失败";
    case STATUS_ERR_AUTH:      return "用户名或口令错误";
    case STATUS_ERR_STATE:     return "当前状态不允许此操作";
    case STATUS_ERR_MEMORY:    return "内存不足";
    default:                   return "未知错误";
    }
}
