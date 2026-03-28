# DSL 使用教程

本教程介绍 DSL 的语法、内置函数及使用方法。编写好的脚本后，使用 `./dslc --run file.dsl` 执行。

---

## 基本语法

- 注释：`// 行尾注释`
- 语句以换行或 `;` 结束
- 块：`{ ... }`
- 变量赋值：`x = expr`
- 表达式支持 `+ - * /`，比较和逻辑运算符 `== != < > <= >= && || !`
- 整数字面量：十进制 / `0x` 十六进制 / `0o` 八进制，支持负号
- 字符串字面量：`"text"`，支持转义 `\n \t \r \\ \"`
- 变量无类型声明，第一次赋值决定类型

---

## 数据类型

| 类型 | 说明 |
|------|------|
| `Int` | 64 位有符号整数（字面量支持十进制 `42`、十六进制 `0xFF`、八进制 `0o77`） |
| `Bytes` | 字节数组（`rand_bytes` / `udp.recv` 等返回） |
| `String` | 字符串字面量（运行时等同于 Bytes） |
| `Bool` | 用 Int 表示（0 为假，非 0 为真） |

---

## 控制流

### loop 块

执行一次的具名代码块，相当于"主函数"。可使用 `break` 跳出。

```dsl
loop main {
  print(42)
}
```

### while 循环

```dsl
i = 0
while (i < 5) {
  print(i)
  i = i + 1
}
```

### for 循环

```dsl
for (i = 0; i < 5; i = i + 1) {
  print(i)
}
```

`for` 语句格式固定：`for (变量=初始值; 条件; 变量=步进表达式)`。

### if / else if / else

```dsl
x = 10
if (x < 0) {
  print(0)
} else if (x < 10) {
  print(1)
} else if (x == 10) {
  print(2)
} else {
  print(3)
}
```

`else if` 链可以任意长，不需要特殊语法——紧跟 `else` 后写 `if` 即可。

### break

跳出最近一层的 `loop`、`while` 或 `for`。在循环外使用 `break` 会被类型检查器报错。

```dsl
i = 0
while (i < 100) {
  if (i == 5) {
    break
  }
  i = i + 1
}
print(i)  // 输出 5
```

---

## 内置函数

### 通用函数

| 函数 | 参数 | 返回 | 说明 |
|------|------|------|------|
| `rand_int(lo, hi)` | Int, Int | Int | 生成 `[lo, hi]` 范围内的随机整数 |
| `rand_bytes(n)` | Int | Bytes | 生成 n 字节的随机数据 |
| `sleep(ms)` | Int | Int 0 | 等待占位（当前版本为空操作） |
| `len(x)` | Bytes/String | Int | 返回字节长度；Int 类型返回 0 |
| `crc32(data)` | Bytes | Int | CRC-32/IEEE 802.3 校验和 |
| `crc16(data)` | Bytes | Int | CRC-16/ARC (IBM) 校验和 |
| `byte_at(data, idx)` | Bytes, Int | Int | 取指定下标的字节（0-based）；越界报运行时错误 |
| `hexdump(data)` | Bytes/String | Int 0 | 打印十六进制查看（每行 16 字节，含偏移 + 十六进制 + ASCII） |
| `printf(fmt, ...)` | String, ... | Int 0 | 格式化输出，支持 `%d` `%i` `%x` `%s`，`%%` 输出 `%` |
| `print(a, b, ...)` | 任意 | Int 0 | 空格分隔打印，Int 输出十进制，Bytes 输出十六进制 |

### UDP 操作

| 调用 | 说明 |
|------|------|
| `udp.send(payload)` | 发送字节数据（当前版本为模拟，不实际发送） |
| `udp.recv(max_len, ...)` | 接收数据报（当前版本始终返回空 Bytes） |
| `udp.ready()` | 检查是否有数据可读（当前版本始终返回 0） |

---

## 预处理指令

| 指令 | 说明 |
|------|------|
| `%define NAME value` | 文本宏替换（标识符和表达式中均可用） |
| `%set NAME expr` | 计算整数表达式并存为宏 |
| `%if expr` | 条件编译开始 |
| `%elif expr` | 备选条件 |
| `%else` | 兜底分支 |
| `%endif` | 结束条件块 |
| `${NAME}` | 引用已定义的宏值 |

---

## 示例

### 基本循环与 break

```dsl
loop main {
  i = 0
  while (i < 10) {
    if (i == 3) {
      break
    }
    i = i + 1
  }
  print(i)  // 输出 3
}
```

### for 循环与 else if

```dsl
for (i = 1; i <= 5; i = i + 1) {
  if (i == 1) {
    print(11)
  } else if (i == 3) {
    print(33)
  } else {
    print(i)
  }
}
// 输出: 11 2 33 4 5
```

### 嵌套 for 循环

```dsl
for (i = 1; i <= 3; i = i + 1) {
  for (j = 1; j <= 3; j = j + 1) {
    printf("%d*%d=%d\n", i, j, i * j)
  }
}
```

### 随机数据与校验和

```dsl
%define PAYLOAD_LEN 64

loop main {
  payload = rand_bytes(${PAYLOAD_LEN})
  c32 = crc32(payload)
  c16 = crc16(payload)
  printf("crc32=%x crc16=%x\n", c32, c16)
}
```

### 发送随机 UDP 数据

```dsl
%define PORT 9000
%set MIN_LEN 64
%set MAX_LEN 1472

loop main {
  payload = rand_bytes(rand_int(${MIN_LEN}, ${MAX_LEN}))
  udp.send(payload)
}
```

### 接收并解析数据包

```dsl
%set MAX_LEN 2048

loop main {
  pkt = udp.recv(${MAX_LEN}, 0)
  if (len(pkt) == 0) {
    // 超时，没有收到数据
    print(0)
  } else {
    printf("len=%d crc=%x\n", len(pkt), crc32(pkt))
    hexdump(pkt)
  }
}
```

### 逐字节校验

```dsl
%set MAX_LEN 2048

loop main {
  pkt = udp.recv(${MAX_LEN}, 0)
  plen = len(pkt)
  idx = 0
  ok = 1
  while (idx < plen) {
    if (byte_at(pkt, idx) != idx) {
      printf("mismatch idx=%d len=%d\n", idx, plen)
      ok = 0
      break
    }
    idx = idx + 1
  }
  if (ok) {
    printf("sequence ok len=%d\n", plen)
  }
}
```

### 字符串与 printf

```dsl
loop main {
  greeting = "hello"
  who = "dsl"
  printf("%s %s %d %x\n", greeting, who, 42, 255)
}
```

### 预处理条件编译

```dsl
%define MODE debug
%set ITERS 10

%if ${ITERS} > 5
  // 仅当 ITERS > 5 时编译此块
  for (i = 0; i < ${ITERS}; i = i + 1) {
    printf("iter %d\n", i)
  }
%else
  print(0)
%endif
```

---

## 构建与运行

```bash
# 构建
make clean && make

# 运行脚本
./dslc --run file.dsl

# 查看 AST
./dslc --dump-ast file.dsl

# 仅查看预处理结果
./dslc --pp-only file.dsl

# 查看 token 流
./dslc --dump-tokens file.dsl

# 运行全部测试
python3 run_tests.py
```

---

## 常见错误排查

| 错误信息 | 原因 |
|----------|------|
| `undefined variable 'x'` | 使用前未赋值，或拼写错误 |
| `byte_at index out of range` | 下标越界 |
| `break outside loop` | `break` 只能在 `loop`/`while`/`for` 内使用 |
| `[type error] ... wrong arg type` | `crc32`/`crc16`/`byte_at` 需要 Bytes 参数；`printf` 第一个参数需为 String |
| `while loop exceeded iteration limit` | `while`/`for` 超过 100,000 次迭代上限 |

---

## 如何编写测试

1. 在 `tests/` 目录创建 `ok_run_XXX.dsl`（运行时测试）或 `ok_XXX.dsl`（AST 测试）
2. 生成期望输出：
   - 运行测试：`./dslc --run tests/ok_run_XXX.dsl > tests/ok_run_XXX.out.txt`
   - AST 测试：`./dslc tests/ok_XXX.dsl > tests/ok_XXX.ast.txt`
3. 运行 `python3 run_tests.py` 确认通过

以上即可快速开始使用 DSL 进行脚本测试。
