#pragma once
// 复制本文件为 secrets.h（已被 .gitignore 排除，不会进仓库），填入你自己的值。
// 网关和所有节点要用同一个密钥。

// 16 字节签名密钥，写成 32 个十六进制字符。生成一个随机的：
//   python -c "import secrets; print(secrets.token_hex(16))"
#define LORA_KEY "0123456789abcdef0123456789abcdef"
