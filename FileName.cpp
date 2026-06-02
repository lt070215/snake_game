#include<bits/stdc++.h>
#include<Windows.h>
#include <unordered_set>
using namespace std;

// 游戏常量定义
const int LOGIC_MAP_WIDTH = 250;
const int LOGIC_MAP_HEIGHT = 250;
const int VIEW_WIDTH = 50;
const int VIEW_HEIGHT = 30;
const int FOOD_RESPAWN_DELAY = 5000;
const int MAX_FOOD_COUNT = 200; // 固定食物总数，避免无限增长
const int MAX_VISIBLE_FOOD = 5; // 屏幕内最多显示5个，避免渲染压力
const int BORDER_GAP = 20; // 边界与食物生成区域的间距
const int GAME_BORDER_LEFT = 50 - BORDER_GAP; // 游戏左边界
const int GAME_BORDER_RIGHT = LOGIC_MAP_WIDTH - 50 + BORDER_GAP; // 游戏右边界
const int GAME_BORDER_TOP = 50 - BORDER_GAP; // 游戏上边界
const int GAME_BORDER_BOTTOM = LOGIC_MAP_HEIGHT - 50 + BORDER_GAP; // 游戏下边界

// 双缓冲全局句柄（严格隔离前台/后台）
HANDLE hOutput = NULL;          // 前台控制台句柄
HANDLE hBufferOutput = NULL;    // 后台缓冲区句柄
SMALL_RECT rectWindow;          // 控制台窗口固定区域
COORD coordBufferSize;          // 后台缓冲区大小
COORD coordZero = { 0, 0 };

// 颜色常量（蛇头纯黑、蛇身鲜红、食物亮黄，白背景；高对比度黑白配色用于提示）
const WORD WHITE_BACK = BACKGROUND_RED | BACKGROUND_GREEN | BACKGROUND_BLUE; // 纯黑前景（蛇头）+ 白背景
const WORD WHITE_BACK_RED = WHITE_BACK | FOREGROUND_RED | FOREGROUND_INTENSITY; // 鲜红前景（蛇身）+ 白背景
const WORD WHITE_BACK_YELLOW = WHITE_BACK | FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY; // 亮黄（食物）+ 白背景
const WORD WHITE_BACK_GRAY = WHITE_BACK | FOREGROUND_INTENSITY; // 灰色（文字/边框）+ 白背景
const WORD BLACK_BACK_WHITE = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY; // 白色文字 + 黑色背景（高对比度提示）

struct Food {
    int x;
    int y;
    bool isActive;
    DWORD createtime;
    Food(int x_, int y_) :x(x_), y(y_), isActive(true), createtime(GetTickCount()) {}
};

size_t getHash(int x, int y) {
    return static_cast<size_t>(x) * LOGIC_MAP_HEIGHT + y;
}

// 初始化双缓冲+控制台（彻底防闪烁+解决VS2022宽字符显示问题）
void initDoubleBuffer() {
    // 关键：强制设置控制台编码为UTF-16，解决VS2022宽字符文字看不见的问题
    SetConsoleOutputCP(1200);
    SetConsoleCP(1200);

    // 获取前台句柄，创建后台缓冲区句柄
    hOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    hBufferOutput = CreateConsoleScreenBuffer(GENERIC_READ | GENERIC_WRITE, 0, NULL, CONSOLE_TEXTMODE_BUFFER, NULL);
    if (hBufferOutput == INVALID_HANDLE_VALUE) {
        MessageBox(NULL, L"创建后台缓冲区失败！", L"错误", MB_OK);
        exit(1);
    }

    // 设置后台缓冲区大小（匹配可视区域+文字行）
    coordBufferSize.X = VIEW_WIDTH + 2;
    coordBufferSize.Y = VIEW_HEIGHT + 4;
    SetConsoleScreenBufferSize(hBufferOutput, coordBufferSize);
    SetConsoleScreenBufferSize(hOutput, coordBufferSize);

    // 固定控制台窗口大小（禁止拉伸，避免重绘闪烁）
    rectWindow.Left = 0;
    rectWindow.Top = 0;
    rectWindow.Right = VIEW_WIDTH + 1;
    rectWindow.Bottom = VIEW_HEIGHT + 3;
    SetConsoleWindowInfo(hOutput, TRUE, &rectWindow);
    SetConsoleWindowInfo(hBufferOutput, TRUE, &rectWindow);

    // 禁用控制台编辑/刷新模式（防闪烁+防止玩家误操作控制台）
    DWORD dwMode = 0;
    GetConsoleMode(hOutput, &dwMode);
    dwMode &= ~(ENABLE_QUICK_EDIT_MODE | ENABLE_INSERT_MODE | ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT);
    SetConsoleMode(hOutput, dwMode);

    // 隐藏光标（避免光标闪烁影响视觉效果）
    CONSOLE_CURSOR_INFO cursorInfo = { 1, FALSE };
    SetConsoleCursorInfo(hOutput, &cursorInfo);
    SetConsoleCursorInfo(hBufferOutput, &cursorInfo);

    // 设置控制台窗口标题
    SetConsoleTitle(L"贪吃蛇 ");
}

// 后台缓冲区绘制单个字符+颜色（核心绘图函数，带越界保护）
void writeChar(int x, int y, WCHAR ch, WORD color = WHITE_BACK) {
    if (x < 0 || x >= coordBufferSize.X || y < 0 || y >= coordBufferSize.Y) return; // 越界保护，避免报错
    DWORD dwWritten = 0;
    COORD pos = { static_cast<SHORT>(x), static_cast<SHORT>(y) };
    WriteConsoleOutputCharacterW(hBufferOutput, &ch, 1, pos, &dwWritten);
    WriteConsoleOutputAttribute(hBufferOutput, &color, 1, pos, &dwWritten);
}

// 绘制字符串（逐字符绘制，无流式刷新，保证双缓冲一致性）
void writeString(int x, int y, const wstring& str, WORD color = WHITE_BACK_GRAY) {
    for (size_t i = 0; i < str.size(); i++) {
        writeChar(x + static_cast<int>(i), y, str[i], color);
    }
}

// 检查单个按键是否按下（非阻塞）
bool isKeyPressed(int key) {
    return (GetAsyncKeyState(key) & 0x8000) != 0;
}

// 检测任意按键按下（实现“按任意键开始”功能）
bool anyKeyPressed() {
    for (int key = VK_BACK; key <= VK_OEM_CLEAR; key++) {
        if (GetAsyncKeyState(key) & 0x8000) {
            Sleep(100); // 清空按键状态，避免跳过游戏
            return true;
        }
    }
    return false;
}

// 判断逻辑坐标是否在可视区域内（避免蛇/食物画出视野）
bool isInView(int logicX, int logicY, int viewCenterX, int viewCenterY) {
    int viewLeft = viewCenterX - VIEW_WIDTH / 2;
    int viewRight = viewCenterX + VIEW_WIDTH / 2;
    int viewUp = viewCenterY - VIEW_HEIGHT / 2;
    int viewDown = viewCenterY + VIEW_HEIGHT / 2;
    return (logicX >= viewLeft && logicX <= viewRight && logicY >= viewUp && logicY <= viewDown);
}

// 逻辑坐标转屏幕坐标（匹配边框偏移，保证绘制位置准确）
pair<int, int> logicToScreen(int logicX, int logicY, int viewCenterX, int viewCenterY) {
    int screenX = logicX - (viewCenterX - VIEW_WIDTH / 2) + 1;
    int screenY = logicY - (viewCenterY - VIEW_HEIGHT / 2) + 1;
    return make_pair(screenX, screenY);
}

// 蛇节点结构体（存储蛇的每个身体部分坐标）
struct SnakeNode {
    int x, y;
    SnakeNode* next;
    SnakeNode(int x_, int y_) : x(x_), y(y_), next(nullptr) {}
};

// 游戏数据结构体（存储游戏所有核心数据）
struct GameData {
    SnakeNode* snakeHead;
    vector<Food>foods;
    unordered_set<size_t> foodPositions;
    int dir;        // 1上2下3左4右5左上6右上7左下8右下
    int score;
    bool isOver;
    int speed;
    int viewCenterX, viewCenterY; // 视野中心（跟随蛇头）
    DWORD lastFoodConsumeTime;

    // 构造函数：初始化游戏数据
    GameData() {
        int initX = LOGIC_MAP_WIDTH / 2;
        int initY = LOGIC_MAP_HEIGHT / 2;
        snakeHead = new SnakeNode(initX, initY);
        snakeHead->next = new SnakeNode(initX - 1, initY);
        snakeHead->next->next = new SnakeNode(initX - 2, initY);

        dir = 4;     // 初始向右移动
        score = 0;
        isOver = false;
        speed = 200; // 初始速度（数值越大，移动越慢）
        viewCenterX = initX;
        viewCenterY = initY;
        lastFoodConsumeTime = 0;

        foods.reserve(MAX_FOOD_COUNT);
        // 修复1：初始食物生成数量匹配 MAX_FOOD_COUNT，不是5000次
        for (int i = 0; i < min(5, MAX_FOOD_COUNT); i++) { // 初始生成5个食物（不超过最大值）
            generateFood();
        }
    }

    // 生成食物（避开蛇身，保证食物不会刷在蛇身上，且不超过最大食物数）
    void generateFood() {
        // 先判断是否已达到最大食物数，避免多余生成
        if (foods.size() >= MAX_FOOD_COUNT) {
            return;
        }

        while (true) {
            int foodX = rand() % (LOGIC_MAP_WIDTH - 100) + 50;
            int foodY = rand() % (LOGIC_MAP_HEIGHT - 100) + 50;
            // 新增：限制食物在游戏边界内生成
            if (foodX < GAME_BORDER_LEFT || foodX > GAME_BORDER_RIGHT ||
                foodY < GAME_BORDER_TOP || foodY > GAME_BORDER_BOTTOM) {
                continue;
            }
            // 新增：计算当前坐标的哈希值
            size_t currentHash = getHash(foodX, foodY);

            // 检查食物是否在蛇身上
            bool onSnake = false;
            SnakeNode* p = snakeHead;
            while (p) {
                if (p->x == foodX && p->y == foodY) {
                    onSnake = true;
                    break;
                }
                p = p->next;
            }

            // 关键优化：用哈希表 O(1) 判断是否与已有食物重叠
            bool overlapWithOtherFood = (foodPositions.find(currentHash) != foodPositions.end());

            // 满足条件则生成食物
            if (!onSnake && !overlapWithOtherFood) {
                foods.emplace_back(foodX, foodY);
                // 插入哈希表
                foodPositions.insert(currentHash);
                break;
            }
        }
    }

    bool checkFoodConsume() {
        int headX = snakeHead->x;
        int headY = snakeHead->y;

        for (auto& food : foods) {
            if (food.isActive && food.x == headX && food.y == headY) {
                food.isActive = false;
                // 修复2：食物被吃掉时，同步从哈希表中删除对应的哈希值
                foodPositions.erase(getHash(food.x, food.y));
                lastFoodConsumeTime = GetTickCount();
                score += 10;
                if (score % 100 == 0 && speed > 50) {
                    speed -= 20;
                }
                return true;
            }
        }
        return false;
    }

    void checkFoodRespawn() {
        DWORD currentTime = GetTickCount();

        vector<Food>validFoods;
        for (auto& food : foods) {
            if (food.isActive) {
                validFoods.push_back(food);
            }
            else {
                // 修复3：清理失效食物时，同步删除哈希表中残留的哈希值（双重保障）
                foodPositions.erase(getHash(food.x, food.y));
            }
        }
        foods.swap(validFoods);

        // 食物重生逻辑：延迟重生 + 保证至少有1个活跃食物
        if (lastFoodConsumeTime != 0 && (currentTime - lastFoodConsumeTime) >= FOOD_RESPAWN_DELAY) {
            generateFood();
            lastFoodConsumeTime = 0;
        }
        bool hasActiveFood = !foods.empty();
        if (!hasActiveFood) {
            generateFood();
        }

        // 补充：保证食物数量不超过最大值，同时不低于1个
        while (foods.size() < max(1, MAX_FOOD_COUNT / 2)) {
            generateFood();
        }
    }

    // 新增：蛇身自撞检测（核心逻辑补充）
    bool checkSelfCollision() {
        int headX = snakeHead->x;
        int headY = snakeHead->y;
        SnakeNode* p = snakeHead->next; // 跳过蛇头，检查后续身体节点
        while (p) {
            if (p->x == headX && p->y == headY) {
                return true;
            }
            p = p->next;
        }
        return false;
    }

    // 析构函数：释放蛇节点内存，避免内存泄漏
    ~GameData() {
        SnakeNode* p = snakeHead;
        while (p) {
            SnakeNode* temp = p;
            p = p->next;
            delete temp;
        }
    }
};

// 绘制游戏所有元素（全在后台缓冲区完成，一次性刷新前台，实现无闪烁）
// 绘制游戏所有元素（全在后台缓冲区完成，一次性刷新前台，实现无闪烁）
void drawGame(GameData& game) {
    // 1. 批量清空后台缓冲区（白背景）
    WORD blankColor = WHITE_BACK;
    WCHAR blankCh = L' ';
    DWORD dwWritten = 0;
    for (SHORT y = 0; y < coordBufferSize.Y; y++) {
        FillConsoleOutputCharacterW(hBufferOutput, blankCh, coordBufferSize.X, { 0, y }, &dwWritten);
        FillConsoleOutputAttribute(hBufferOutput, blankColor, coordBufferSize.X, { 0, y }, &dwWritten);
    }

    // 2. 绘制游戏窗口边框（灰色，原有控制台边框，不变）
    for (int x = 0; x <= VIEW_WIDTH + 1; x++) writeChar(x, 0, L'#', WHITE_BACK_GRAY);
    for (int x = 0; x <= VIEW_WIDTH + 1; x++) writeChar(x, VIEW_HEIGHT + 1, L'#', WHITE_BACK_GRAY);
    for (int y = 1; y <= VIEW_HEIGHT; y++) {
        writeChar(0, y, L'#', WHITE_BACK_GRAY);
        writeChar(VIEW_WIDTH + 1, y, L'#', WHITE_BACK_GRAY);
    }

    // 新增：绘制可视化碰撞边界（逻辑地图的GAME_BORDER，蛇撞到此边界游戏结束）
    WCHAR borderChar = L'█'; // 边界字符，和窗口边框#区分开，更醒目
    int viewLeft = game.viewCenterX - VIEW_WIDTH / 2;
    int viewRight = game.viewCenterX + VIEW_WIDTH / 2;
    int viewUp = game.viewCenterY - VIEW_HEIGHT / 2;
    int viewDown = game.viewCenterY + VIEW_HEIGHT / 2;

    // 绘制左边界（GAME_BORDER_LEFT）：垂直直线
    if (GAME_BORDER_LEFT >= viewLeft && GAME_BORDER_LEFT <= viewRight) {
        for (int y = GAME_BORDER_TOP; y <= GAME_BORDER_BOTTOM; y++) {
            if (isInView(GAME_BORDER_LEFT, y, game.viewCenterX, game.viewCenterY)) {
                auto screenPos = logicToScreen(GAME_BORDER_LEFT, y, game.viewCenterX, game.viewCenterY);
                writeChar(screenPos.first, screenPos.second, borderChar, WHITE_BACK_GRAY);
            }
        }
    }

    // 绘制右边界（GAME_BORDER_RIGHT）：垂直直线
    if (GAME_BORDER_RIGHT >= viewLeft && GAME_BORDER_RIGHT <= viewRight) {
        for (int y = GAME_BORDER_TOP; y <= GAME_BORDER_BOTTOM; y++) {
            if (isInView(GAME_BORDER_RIGHT, y, game.viewCenterX, game.viewCenterY)) {
                auto screenPos = logicToScreen(GAME_BORDER_RIGHT, y, game.viewCenterX, game.viewCenterY);
                writeChar(screenPos.first, screenPos.second, borderChar, WHITE_BACK_GRAY);
            }
        }
    }

    // 绘制上边界（GAME_BORDER_TOP）：水平直线
    if (GAME_BORDER_TOP >= viewUp && GAME_BORDER_TOP <= viewDown) {
        for (int x = GAME_BORDER_LEFT; x <= GAME_BORDER_RIGHT; x++) {
            if (isInView(x, GAME_BORDER_TOP, game.viewCenterX, game.viewCenterY)) {
                auto screenPos = logicToScreen(x, GAME_BORDER_TOP, game.viewCenterX, game.viewCenterY);
                writeChar(screenPos.first, screenPos.second, borderChar, WHITE_BACK_GRAY);
            }
        }
    }

    // 绘制下边界（GAME_BORDER_BOTTOM）：水平直线
    if (GAME_BORDER_BOTTOM >= viewUp && GAME_BORDER_BOTTOM <= viewDown) {
        for (int x = GAME_BORDER_LEFT; x <= GAME_BORDER_RIGHT; x++) {
            if (isInView(x, GAME_BORDER_BOTTOM, game.viewCenterX, game.viewCenterY)) {
                auto screenPos = logicToScreen(x, GAME_BORDER_BOTTOM, game.viewCenterX, game.viewCenterY);
                writeChar(screenPos.first, screenPos.second, borderChar, WHITE_BACK_GRAY);
            }
        }
    }

    // 3. 绘制蛇头（纯黑+白背景）
    if (isInView(game.snakeHead->x, game.snakeHead->y, game.viewCenterX, game.viewCenterY)) {
        pair<int, int> headPos = logicToScreen(game.snakeHead->x, game.snakeHead->y, game.viewCenterX, game.viewCenterY);
        int sx = headPos.first;
        int sy = headPos.second;
        writeChar(sx, sy, L'■', WHITE_BACK);
    }

    // 4. 绘制蛇身（鲜红+白背景）
    SnakeNode* p = game.snakeHead->next;
    while (p) {
        if (isInView(p->x, p->y, game.viewCenterX, game.viewCenterY)) {
            pair<int, int> bodyPos = logicToScreen(p->x, p->y, game.viewCenterX, game.viewCenterY);
            int sx = bodyPos.first;
            int sy = bodyPos.second;
            writeChar(sx, sy, L'□', WHITE_BACK_RED);
        }
        p = p->next;
    }

    // 5. 绘制食物（亮黄+白背景）
    int visibleFoodCount = 0; // 记录当前屏幕内绘制的食物数量
    for (auto& food :game.foods) {
        // 限制屏幕内食物数量（不超过 MAX_VISIBLE_FOOD）
        if (food.isActive && isInView(food.x, food.y, game.viewCenterX, game.viewCenterY) && visibleFoodCount < MAX_VISIBLE_FOOD) {
            pair<int, int> foodPos = logicToScreen(food.x, food.y, game.viewCenterX, game.viewCenterY);
            int sx = foodPos.first;
            int sy = foodPos.second;
            writeChar(sx, sy, L'●', WHITE_BACK_YELLOW);
            visibleFoodCount++; // 计数+1，避免绘制过多
        }
    }
    // 6. 绘制分数、速度等信息（灰色）
    wstring scoreStr = L"分数：" + to_wstring(game.score) + L" | 速度：" + to_wstring(game.speed) + L"ms | ESC退出 | 方向键控制";
    wstring posStr = L"蛇头位置：X=" + to_wstring(game.snakeHead->x) + L" Y=" + to_wstring(game.snakeHead->y);
    writeString(1, VIEW_HEIGHT + 2, scoreStr, WHITE_BACK_GRAY);
    writeString(1, VIEW_HEIGHT + 3, posStr, WHITE_BACK_GRAY);

    // 7. 一次性将后台缓冲区刷新到前台（无闪烁核心）
    SetConsoleActiveScreenBuffer(hBufferOutput);
}

// 蛇移动逻辑（纯数据计算，无绘图，保证逻辑与绘制分离）
void moveSnake(GameData& game) {
    // 计算新蛇头坐标
    int newX = game.snakeHead->x;
    int newY = game.snakeHead->y;
    switch (game.dir) {
    case 1: newY--; break;    // 上
    case 2: newY++; break;    // 下
    case 3: newX--; break;    // 左
    case 4: newX++; break;    // 右
    case 5: newX--; newY--; break; // 左上
    case 6: newX++; newY--; break; // 右上
    case 7: newX--; newY++; break; // 左下
    case 8: newX++; newY++; break; // 右下
    }

    // 视野中心跟随蛇头移动
    game.viewCenterX = newX;
    game.viewCenterY = newY;

    // 创建新蛇头（插在链表最前面，实现蛇的移动）
    SnakeNode* newHead = new SnakeNode(newX, newY);
    newHead->next = game.snakeHead;
    game.snakeHead = newHead;

    // 吃食物逻辑：不删尾节（蛇变长），否则删尾节（保持蛇身长度）
    bool hasEatenFood = game.checkFoodConsume();
    if (!hasEatenFood) {
        // 修复4：尾节点删除逻辑优化，增加边界判断，避免空指针
        if (game.snakeHead->next == nullptr) {
            // 蛇只有一个节点，无需删除尾节点（初始蛇有3个节点，此情况极少触发）
            return;
        }
        SnakeNode* pre = game.snakeHead;
        SnakeNode* cur = game.snakeHead->next;
        while (cur && cur->next) {
            pre = cur;
            cur = cur->next;
        }
        if (cur) {
            pre->next = nullptr;
            delete cur;
        }
    }

    game.checkFoodRespawn();

    // 边界撞墙检测
    int snakeHeadX = game.snakeHead->x;
    int snakeHeadY = game.snakeHead->y;
    if (snakeHeadX < GAME_BORDER_LEFT || snakeHeadX > GAME_BORDER_RIGHT ||
        snakeHeadY < GAME_BORDER_TOP || snakeHeadY > GAME_BORDER_BOTTOM) {
        game.isOver = true;
    }

    // 新增：蛇身自撞检测，撞自己则游戏结束
    if (game.checkSelfCollision()) {
        game.isOver = true;
    }
}

// 方向控制（防反向+支持斜向移动，提升游戏体验）
void controlDir(GameData& game) {
    // 组合键（斜向）优先
    if (isKeyPressed(VK_LEFT) && isKeyPressed(VK_UP) && game.dir != 8) game.dir = 5;
    else if (isKeyPressed(VK_RIGHT) && isKeyPressed(VK_UP) && game.dir != 7) game.dir = 6;
    else if (isKeyPressed(VK_LEFT) && isKeyPressed(VK_DOWN) && game.dir != 6) game.dir = 7;
    else if (isKeyPressed(VK_RIGHT) && isKeyPressed(VK_DOWN) && game.dir != 5) game.dir = 8;
    // 单方向键，禁止反向（避免蛇直接撞自己）
    else if (isKeyPressed(VK_UP) && game.dir != 2) game.dir = 1;
    else if (isKeyPressed(VK_DOWN) && game.dir != 1) game.dir = 2;
    else if (isKeyPressed(VK_LEFT) && game.dir != 4) game.dir = 3;
    else if (isKeyPressed(VK_RIGHT) && game.dir != 3) game.dir = 4;
    // ESC键退出游戏
    else if (isKeyPressed(VK_ESCAPE)) game.isOver = true;
}

// 主函数（游戏入口，串联所有逻辑）
int main() {
    // 1. 初始化双缓冲
    initDoubleBuffer();

    // 2. 初始化随机数种子（保证食物生成位置随机）
    srand((unsigned int)time(0));

    // 3. 初始化游戏数据
    GameData game;

    // 4. 初始提示界面（清晰可见：黑底+白字+白边框）
    wstring startTip = L"按任意键开始游戏！"; // 给提示文字赋值，核心关键
    int tipX = (VIEW_WIDTH + 2 - startTip.size()) / 2; // 水平居中计算
    int tipY = VIEW_HEIGHT / 2; // 垂直居中计算

    // 清空后台缓冲区为纯黑背景
    WORD blankColor = 0;
    WCHAR blankCh = L' ';
    DWORD dwWritten = 0;
    for (SHORT y = 0; y < coordBufferSize.Y; y++) {
        FillConsoleOutputCharacterW(hBufferOutput, blankCh, coordBufferSize.X, { 0, y }, &dwWritten);
        FillConsoleOutputAttribute(hBufferOutput, blankColor, coordBufferSize.X, { 0, y }, &dwWritten);
    }

    // 绘制提示文字（白色+黑背景，高对比度，清晰可见）
    writeString(tipX, tipY, startTip, BLACK_BACK_WHITE);
    // 绘制提示边框（和文字同色，更醒目，包围文字）
    int borderX = tipX - 2;
    int borderY = tipY - 1;
    int borderWidth = startTip.size() + 4;
    for (int x = borderX; x < borderX + borderWidth; x++) {
        writeChar(x, borderY, L'-', BLACK_BACK_WHITE);
        writeChar(x, borderY + 2, L'-', BLACK_BACK_WHITE);
    }
    writeChar(borderX, borderY + 1, L'|', BLACK_BACK_WHITE);
    writeChar(borderX + borderWidth - 1, borderY + 1, L'|', BLACK_BACK_WHITE);

    // 一次性刷新到前台，提示文字保持显示直到按任意键
    SetConsoleActiveScreenBuffer(hBufferOutput);

    // 等待任意键按下，支持ESC直接退出
    while (!anyKeyPressed()) {
        Sleep(50);
        if (isKeyPressed(VK_ESCAPE)) return 0;
    }

    // 5. 游戏主循环（持续运行直到游戏结束）
    while (!game.isOver) {
        controlDir(game);  // 方向控制
        moveSnake(game);   // 蛇移动
        drawGame(game);    // 绘制游戏画面
        Sleep(game.speed); // 控制游戏帧率（蛇移动间隔）
    }

    // 6. 游戏结束界面
    SetConsoleActiveScreenBuffer(hOutput);
    system("cls");
    cout << "===== 游戏结束 =====" << endl;
    cout << "最终分数：" << game.score << endl;
    cout << "感谢游玩！按任意键退出..." << endl;
    system("pause>nul");

    return 0;
} 