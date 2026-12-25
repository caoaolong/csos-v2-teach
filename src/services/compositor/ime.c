#include "comp.h"
#include "ime.h"
#include "i18n.h"
#include "tfont.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IME_MAX_BUF 32
#define IME_MAX_SYL 10
#define IME_MAX_CAND 9
#define IME_CAND_BYTES 32
#define IME_BAR_H 34u
#define IME_PAD 10u
#define IME_RADIUS 6u

typedef struct ime_syl
{
    const char *py;
    const char *chars; /* 按常用度排序的单字候选（UTF-8） */
} ime_syl_t;

typedef struct ime_phrase
{
    const char *py;
    const char *words; /* 空格分隔的候选词（UTF-8） */
} ime_phrase_t;

/* 常用单音节表：支持完整拼音分段与单字候选 */
static const ime_syl_t g_syls[] = {
    {"a", "啊阿"},
    {"ai", "爱哀挨艾碍"},
    {"an", "安按暗案岸"},
    {"ang", "昂"},
    {"ao", "奥熬傲"},
    {"ba", "把八吧爸巴拔"},
    {"bai", "白百摆败拜"},
    {"ban", "办半班版板搬"},
    {"bang", "帮棒榜"},
    {"bao", "包报保宝抱暴"},
    {"bei", "被北备背杯倍"},
    {"ben", "本笨奔"},
    {"beng", "蹦"},
    {"bi", "比必笔闭币毕避"},
    {"bian", "边变便编遍辩"},
    {"biao", "表标"},
    {"bie", "别"},
    {"bing", "并病兵冰"},
    {"bo", "波播博伯脖"},
    {"bu", "不部步布补捕"},
    {"ca", "擦"},
    {"cai", "才菜采彩财猜"},
    {"can", "参餐残惨"},
    {"cang", "藏仓"},
    {"cao", "草操"},
    {"ce", "策测侧册"},
    {"ceng", "层曾"},
    {"cha", "查茶差插叉"},
    {"chai", "拆柴"},
    {"chan", "产颤缠"},
    {"chang", "长场常唱厂尝"},
    {"chao", "超朝吵炒"},
    {"che", "车扯彻"},
    {"chen", "陈沉晨称尘"},
    {"cheng", "成城程称承乘"},
    {"chi", "吃持迟池尺"},
    {"chong", "重冲充虫"},
    {"chou", "抽愁丑臭"},
    {"chu", "出处初除楚"},
    {"chuan", "传穿船串"},
    {"chuang", "创床窗闯"},
    {"chui", "吹垂"},
    {"chun", "春纯唇"},
    {"ci", "次此词磁刺"},
    {"cong", "从聪葱"},
    {"cu", "粗促醋"},
    {"cuan", "窜"},
    {"cui", "催脆"},
    {"cun", "存村寸"},
    {"cuo", "错措"},
    {"da", "大打达答搭"},
    {"dai", "带代待戴袋"},
    {"dan", "但单担蛋淡弹"},
    {"dang", "当党挡"},
    {"dao", "到道倒导盗"},
    {"de", "的得德地"},
    {"deng", "等灯登"},
    {"di", "地第底低帝弟"},
    {"dian", "点电店典垫"},
    {"diao", "掉调钓吊"},
    {"die", "爹跌叠"},
    {"ding", "定顶订丁"},
    {"diu", "丢"},
    {"dong", "东动懂冬洞"},
    {"dou", "都斗豆逗"},
    {"du", "度读独毒堵肚"},
    {"duan", "段短断端"},
    {"dui", "对队堆"},
    {"dun", "顿蹲盾"},
    {"duo", "多朵躲夺"},
    {"e", "饿额鹅恶"},
    {"en", "恩"},
    {"er", "二儿而耳"},
    {"fa", "发法罚"},
    {"fan", "反饭翻烦范"},
    {"fang", "方放房防访"},
    {"fei", "非飞费肥废"},
    {"fen", "分份粉奋"},
    {"feng", "风封峰丰疯"},
    {"fo", "佛"},
    {"fou", "否"},
    {"fu", "父服福副复付夫扶"},
    {"ga", "嘎"},
    {"gai", "该改盖概"},
    {"gan", "干感赶敢甘"},
    {"gang", "刚钢港"},
    {"gao", "高告搞糕"},
    {"ge", "个各歌哥格隔"},
    {"gei", "给"},
    {"gen", "跟根"},
    {"geng", "更耕"},
    {"gong", "工公共功宫供"},
    {"gou", "够狗购沟构"},
    {"gu", "古故顾骨鼓谷"},
    {"gua", "挂瓜刮"},
    {"guai", "怪乖"},
    {"guan", "关管观官馆惯"},
    {"guang", "光广逛"},
    {"gui", "贵归鬼规柜"},
    {"gun", "滚"},
    {"guo", "国过果锅"},
    {"ha", "哈"},
    {"hai", "还海害孩"},
    {"han", "汉喊含寒汗"},
    {"hang", "行航"},
    {"hao", "好号毫豪耗"},
    {"he", "和合河喝何核"},
    {"hei", "黑嘿"},
    {"hen", "很恨狠"},
    {"heng", "横恒"},
    {"hong", "红洪"},
    {"hou", "后候厚猴"},
    {"hu", "户护湖呼胡虎"},
    {"hua", "话化花画华划"},
    {"huai", "坏怀"},
    {"huan", "换还欢环缓"},
    {"huang", "黄慌皇"},
    {"hui", "会回汇灰挥"},
    {"hun", "混婚魂"},
    {"huo", "或活火货获"},
    {"ji", "机几及记级计技基"},
    {"jia", "家加价假架佳"},
    {"jian", "件见间建简检坚"},
    {"jiang", "将讲江降奖"},
    {"jiao", "叫教交角脚觉"},
    {"jie", "接解结界节街"},
    {"jin", "进金近今紧尽"},
    {"jing", "经精京静景警"},
    {"jiong", "窘"},
    {"jiu", "就九久酒旧救"},
    {"ju", "局举句据居具"},
    {"juan", "卷捐"},
    {"jue", "觉决绝"},
    {"jun", "军均君"},
    {"ka", "卡咖"},
    {"kai", "开凯"},
    {"kan", "看砍刊"},
    {"kang", "抗康"},
    {"kao", "考靠烤"},
    {"ke", "可克科客课刻"},
    {"ken", "肯啃"},
    {"keng", "坑"},
    {"kong", "空控孔恐"},
    {"kou", "口扣"},
    {"ku", "苦哭库裤酷"},
    {"kua", "跨夸"},
    {"kuai", "快块筷"},
    {"kuan", "宽款"},
    {"kuang", "况狂矿框"},
    {"kui", "亏愧"},
    {"kun", "困"},
    {"kuo", "扩"},
    {"la", "拉啦辣"},
    {"lai", "来赖"},
    {"lan", "蓝兰拦懒"},
    {"lang", "浪狼"},
    {"lao", "老劳牢"},
    {"le", "了乐"},
    {"lei", "类累泪雷"},
    {"leng", "冷愣"},
    {"li", "里理力立利离例"},
    {"lian", "连脸练联恋"},
    {"liang", "两量亮凉良"},
    {"liao", "了料聊疗"},
    {"lie", "列烈裂"},
    {"lin", "林临邻"},
    {"ling", "零令领另灵"},
    {"liu", "六流留刘"},
    {"long", "龙隆笼"},
    {"lou", "楼漏"},
    {"lu", "路陆录露炉"},
    {"lv", "绿旅律率虑"},
    {"luan", "乱"},
    {"lun", "论轮"},
    {"luo", "落罗络"},
    {"ma", "吗妈马码麻"},
    {"mai", "买卖埋"},
    {"man", "满慢漫"},
    {"mang", "忙盲"},
    {"mao", "毛猫冒帽"},
    {"me", "么"},
    {"mei", "没美每妹梅"},
    {"men", "们门闷"},
    {"meng", "梦蒙猛"},
    {"mi", "米密迷秘"},
    {"mian", "面免棉"},
    {"miao", "秒妙苗"},
    {"mie", "灭"},
    {"min", "民敏"},
    {"ming", "名明命"},
    {"miu", "谬"},
    {"mo", "摸模魔末默"},
    {"mou", "某谋"},
    {"mu", "目木母幕"},
    {"na", "那拿哪纳"},
    {"nai", "奶耐"},
    {"nan", "难男南"},
    {"nang", "囊"},
    {"nao", "脑闹"},
    {"ne", "呢"},
    {"nei", "内"},
    {"nen", "嫩"},
    {"neng", "能"},
    {"ni", "你尼泥拟逆腻匿妮霓"},
    {"nian", "年念粘"},
    {"niang", "娘"},
    {"niao", "鸟尿"},
    {"nie", "捏"},
    {"nin", "您"},
    {"ning", "宁凝"},
    {"niu", "牛扭"},
    {"nong", "农弄浓"},
    {"nu", "努怒"},
    {"nv", "女"},
    {"nuan", "暖"},
    {"nuo", "挪诺"},
    {"o", "哦"},
    {"ou", "欧偶"},
    {"pa", "怕爬帕"},
    {"pai", "排拍派"},
    {"pan", "盘判盼"},
    {"pang", "旁胖"},
    {"pao", "跑泡炮"},
    {"pei", "配陪赔"},
    {"pen", "盆喷"},
    {"peng", "朋碰棚"},
    {"pi", "批皮匹屁"},
    {"pian", "片篇偏骗"},
    {"piao", "票飘漂"},
    {"pie", "撇"},
    {"pin", "品拼贫"},
    {"ping", "平评瓶凭"},
    {"po", "破婆迫"},
    {"pu", "普铺扑朴"},
    {"qi", "起其期气器七奇"},
    {"qia", "恰卡"},
    {"qian", "前钱千签浅"},
    {"qiang", "强枪墙抢"},
    {"qiao", "桥巧敲"},
    {"qie", "切且"},
    {"qin", "亲琴勤"},
    {"qing", "请清情轻青"},
    {"qiong", "穷"},
    {"qiu", "球求秋"},
    {"qu", "去取区趣"},
    {"quan", "全权劝圈"},
    {"que", "却确缺"},
    {"qun", "群"},
    {"ran", "然染燃"},
    {"rang", "让嚷"},
    {"rao", "绕扰"},
    {"re", "热惹"},
    {"ren", "人认任仁忍"},
    {"reng", "仍扔"},
    {"ri", "日"},
    {"rong", "容荣融"},
    {"rou", "肉柔"},
    {"ru", "如入乳"},
    {"ruan", "软"},
    {"rui", "锐"},
    {"run", "润"},
    {"ruo", "若弱"},
    {"sa", "撒洒"},
    {"sai", "赛塞"},
    {"san", "三散伞"},
    {"sang", "桑嗓"},
    {"sao", "扫嫂"},
    {"se", "色涩"},
    {"sen", "森"},
    {"sha", "杀沙傻厦"},
    {"shai", "晒"},
    {"shan", "山闪善扇"},
    {"shang", "上商伤尚"},
    {"shao", "少烧稍"},
    {"she", "社设射舍蛇"},
    {"shei", "谁"},
    {"shen", "什身深神甚"},
    {"sheng", "生声省胜升"},
    {"shi", "是时事实市试十"},
    {"shou", "手受收首售"},
    {"shu", "书数树术输熟"},
    {"shua", "刷耍"},
    {"shuai", "帅摔"},
    {"shuan", "拴"},
    {"shuang", "双爽"},
    {"shui", "水谁睡"},
    {"shun", "顺"},
    {"shuo", "说硕"},
    {"si", "四思死司丝"},
    {"song", "送松宋"},
    {"sou", "搜"},
    {"su", "速素诉苏"},
    {"suan", "算酸"},
    {"sui", "随岁虽碎"},
    {"sun", "孙损"},
    {"suo", "所索缩"},
    {"ta", "他她它塔踏"},
    {"tai", "太台态抬"},
    {"tan", "谈探弹叹"},
    {"tang", "唐堂汤躺"},
    {"tao", "套逃桃讨"},
    {"te", "特"},
    {"teng", "疼腾"},
    {"ti", "体提题替踢"},
    {"tian", "天田填甜"},
    {"tiao", "条跳调挑"},
    {"tie", "铁贴"},
    {"ting", "听停庭挺"},
    {"tong", "同通统痛童"},
    {"tou", "头投透"},
    {"tu", "图土突途"},
    {"tuan", "团"},
    {"tui", "推退腿"},
    {"tun", "吞"},
    {"tuo", "托脱拖"},
    {"wa", "挖娃瓦"},
    {"wai", "外歪"},
    {"wan", "完万晚玩碗"},
    {"wang", "王网往望忘"},
    {"wei", "为位未委味卫"},
    {"wen", "问文闻稳温"},
    {"weng", "翁"},
    {"wo", "我握卧窝"},
    {"wu", "无物五务屋武"},
    {"xi", "西系息喜习细"},
    {"xia", "下夏吓虾"},
    {"xian", "现先线县显限"},
    {"xiang", "想向相像香"},
    {"xiao", "小笑校消效"},
    {"xie", "写些谢鞋协"},
    {"xin", "新心信欣"},
    {"xing", "行性星形兴"},
    {"xiong", "兄雄熊"},
    {"xiu", "修休秀"},
    {"xu", "需许续虚"},
    {"xuan", "选宣布悬"},
    {"xue", "学雪血"},
    {"xun", "寻训迅"},
    {"ya", "呀压牙雅"},
    {"yan", "眼言烟严演"},
    {"yang", "样阳养洋"},
    {"yao", "要药摇咬"},
    {"ye", "也业夜叶页"},
    {"yi", "一以已意义衣"},
    {"yin", "因音引印银"},
    {"ying", "应影英营迎"},
    {"yo", "哟"},
    {"yong", "用永勇拥"},
    {"you", "有又由油游"},
    {"yu", "与于语雨鱼玉"},
    {"yuan", "元原员远园"},
    {"yue", "月越阅约"},
    {"yun", "运云允"},
    {"za", "杂砸"},
    {"zai", "在再载灾"},
    {"zan", "咱赞暂"},
    {"zang", "脏葬"},
    {"zao", "早造遭澡"},
    {"ze", "则责择"},
    {"zei", "贼"},
    {"zen", "怎"},
    {"zeng", "增曾"},
    {"zha", "扎炸渣"},
    {"zhai", "摘窄债"},
    {"zhan", "站战展占粘"},
    {"zhang", "张长章涨掌"},
    {"zhao", "找照着招"},
    {"zhe", "这着者折"},
    {"zhen", "真阵镇针"},
    {"zheng", "正整政争证"},
    {"zhi", "只知制直指之"},
    {"zhong", "中种重终众"},
    {"zhou", "周州舟轴"},
    {"zhu", "主住注助猪"},
    {"zhua", "抓"},
    {"zhuan", "转专赚"},
    {"zhuang", "装状撞"},
    {"zhui", "追"},
    {"zhun", "准"},
    {"zhuo", "桌捉"},
    {"zi", "子自字资紫"},
    {"zong", "总宗纵"},
    {"zou", "走奏"},
    {"zu", "组族足祖"},
    {"zuan", "钻"},
    {"zui", "最嘴罪"},
    {"zun", "尊"},
    {"zuo", "作做坐左座"},
};

/* 常用多字词与高频单音节词 */
static const ime_phrase_t g_phrases[] = {
    {"nihao", "你好"},
    {"zaijian", "再见"},
    {"xiexie", "谢谢"},
    {"duibuqi", "对不起"},
    {"meiguanxi", "没关系"},
    {"zhongguo", "中国"},
    {"zhongwen", "中文"},
    {"yingwen", "英文"},
    {"shijie", "世界"},
    {"renmin", "人民"},
    {"diannao", "电脑"},
    {"jisuanji", "计算机"},
    {"wenjian", "文件"},
    {"wenjianjia", "文件夹"},
    {"wenben", "文本"},
    {"bianji", "编辑"},
    {"baocun", "保存"},
    {"dakai", "打开"},
    {"guanbi", "关闭"},
    {"shezhi", "设置"},
    {"xitong", "系统"},
    {"kaishi", "开始"},
    {"chongqi", "重启"},
    {"chongxin", "重新"},
    {"guanji", "关机"},
    {"shurufa", "输入法"},
    {"pinyin", "拼音"},
    {"shuru", "输入"},
    {"shuchu", "输出"},
    {"xianshi", "显示"},
    {"zhuomian", "桌面"},
    {"chuangkou", "窗口"},
    {"renwu", "任务"},
    {"yuyan", "语言"},
    {"shijian", "时间 事件"},
    {"riqi", "日期"},
    {"wenzi", "文字"},
    {"ceshi", "测试"},
    {"fangan", "方案"},
    {"yingyong", "应用"},
    {"chengxu", "程序"},
    {"mingling", "命令"},
    {"zhongduan", "终端"},
    {"jishiben", "记事本"},
    {"ziyuan", "资源"},
    {"guanliyuan", "管理员"},
    {"yonghu", "用户"},
    {"mima", "密码"},
    {"denglu", "登录"},
    {"zhuce", "注册"},
    {"tuichu", "退出"},
    {"jixu", "继续"},
    {"quxiao", "取消"},
    {"queding", "确定"},
    {"bangzhu", "帮助"},
    {"gengxin", "更新"},
    {"banben", "版本"},
    {"xinxi", "信息"},
    {"xiaoxi", "消息"},
    {"tongzhi", "通知"},
    {"zhuyi", "注意"},
    {"wenti", "问题"},
    {"jiejue", "解决"},
    {"fangfa", "方法"},
    {"yuanyin", "原因"},
    {"jieguo", "结果"},
    {"kaifa", "开发"},
    {"sheji", "设计"},
    {"zhizuo", "制作"},
    {"wancheng", "完成"},
    {"chenggong", "成功"},
    {"shibai", "失败"},
    {"cuowu", "错误"},
    {"jinggao", "警告"},
    {"tishi", "提示"},
    {"shuoming", "说明"},
    {"beijing", "北京"},
    {"shanghai", "上海"},
    {"pengyou", "朋友"},
    {"laoshi", "老师"},
    {"xuesheng", "学生"},
    {"tongxue", "同学"},
    {"gongzuo", "工作"},
    {"xuexi", "学习"},
    {"shenghuo", "生活"},
    {"jiaoyu", "教育"},
    {"kexue", "科学"},
    {"jishu", "技术"},
    {"fazhan", "发展"},
    {"shehui", "社会"},
    {"guojia", "国家"},
    {"gongsi", "公司"},
    {"chanpin", "产品"},
    {"fuwu", "服务"},
    {"guanli", "管理"},
    {"anquan", "安全"},
    {"wendang", "文档"},
    {"tupian", "图片"},
    {"yinyue", "音乐"},
    {"shipin", "视频"},
    {"youxi", "游戏"},
    {"wangluo", "网络"},
    {"lianwang", "联网"},
    {"wangzhan", "网站"},
    {"liulan", "浏览"},
    {"sousuo", "搜索"},
    {"xiazai", "下载"},
    {"shangchuan", "上传"},
    {"anzhuang", "安装"},
};

static int g_active;
static int g_composing;
static int g_shift;
static char g_buf[IME_MAX_BUF + 1];
static int g_buf_len;
static int g_prefix_len;
static char g_cands[IME_MAX_CAND][IME_CAND_BYTES];
static int g_ncand;
static int g_sel;

static uint32_t *g_layer_px;
static size_t g_layer_cap;
static uint32_t g_layer_x;
static uint32_t g_layer_y;
static uint32_t g_layer_w;
static uint32_t g_layer_h;
static int g_layer_valid;

static int sscale(void)
{
    return g_compositor.renderer.scale < 1 ? 1 : (int)g_compositor.renderer.scale;
}

static int syl_find(const char *p, int len)
{
    unsigned long i;

    for (i = 0; i < sizeof(g_syls) / sizeof(g_syls[0]); i++)
    {
        if ((int)strlen(g_syls[i].py) == len && memcmp(g_syls[i].py, p, (size_t)len) == 0)
            return (int)i;
    }
    return -1;
}

typedef struct ime_seg
{
    int syl[IME_MAX_SYL];
    int count;
} ime_seg_t;

static int seg_rec(const char *p, int len, int pos, ime_seg_t *out, int depth)
{
    int l;
    int maxlen;

    if (pos >= len)
    {
        out->count = depth;
        return 1;
    }
    if (depth >= IME_MAX_SYL)
        return 0;
    maxlen = len - pos;
    if (maxlen > 6)
        maxlen = 6;
    for (l = maxlen; l >= 1; l--)
    {
        int si = syl_find(p + pos, l);

        if (si < 0)
            continue;
        out->syl[depth] = si;
        if (seg_rec(p, len, pos + l, out, depth + 1))
            return 1;
    }
    return 0;
}

static void cand_add(const char *s)
{
    size_t n;
    int i;

    if (g_ncand >= IME_MAX_CAND || s == NULL || s[0] == '\0')
        return;
    n = strlen(s);
    if (n + 1 > IME_CAND_BYTES)
        return;
    for (i = 0; i < g_ncand; i++)
    {
        if (strcmp(g_cands[i], s) == 0)
            return;
    }
    memcpy(g_cands[g_ncand], s, n + 1);
    g_ncand++;
}

static void add_phrases(const char *py, int plen)
{
    unsigned long i;

    for (i = 0; i < sizeof(g_phrases) / sizeof(g_phrases[0]); i++)
    {
        const char *w;

        if ((int)strlen(g_phrases[i].py) != plen ||
            memcmp(g_phrases[i].py, py, (size_t)plen) != 0)
            continue;
        w = g_phrases[i].words;
        while (*w != '\0' && g_ncand < IME_MAX_CAND)
        {
            char tmp[IME_CAND_BYTES];
            int n = 0;

            while (*w == ' ')
                w++;
            if (*w == '\0')
                break;
            while (*w != '\0' && *w != ' ')
            {
                if (n + 1 < IME_CAND_BYTES)
                    tmp[n++] = *w;
                w++;
            }
            tmp[n] = '\0';
            if (n > 0)
                cand_add(tmp);
        }
    }
}

static void add_single_chars(const char *chars)
{
    unsigned long pos = 0;
    unsigned long len = strlen(chars);

    while (pos < len && g_ncand < IME_MAX_CAND)
    {
        uint32_t cp;
        unsigned long nb = input_utf8_decode(chars + pos, len - pos, &cp);
        char tmp[4];
        unsigned long e = input_utf8_encode(cp, tmp);
        char s[5];

        memcpy(s, tmp, e);
        s[e] = '\0';
        cand_add(s);
        pos += nb;
    }
}

static void combo_rec(const ime_seg_t *seg, int idx, char *out, int outlen)
{
    const char *chars;
    unsigned long pos = 0;
    unsigned long len;

    if (g_ncand >= IME_MAX_CAND)
        return;
    if (idx >= seg->count)
    {
        out[outlen] = '\0';
        cand_add(out);
        return;
    }
    chars = g_syls[seg->syl[idx]].chars;
    len = strlen(chars);
    while (pos < len && g_ncand < IME_MAX_CAND)
    {
        uint32_t cp;
        unsigned long nb = input_utf8_decode(chars + pos, len - pos, &cp);
        char tmp[4];
        unsigned long e = input_utf8_encode(cp, tmp);

        if (outlen + (int)e + 1 < IME_CAND_BYTES)
        {
            memcpy(out + outlen, tmp, e);
            combo_rec(seg, idx + 1, out, outlen + (int)e);
        }
        pos += nb;
    }
}

/* ---- overlay 图层绘制（预乘 ARGB） ---- */
static void lpx_blend(int x, int y, uint32_t color, uint32_t alpha)
{
    uint32_t *p;
    uint32_t sr;
    uint32_t sg;
    uint32_t sb;
    uint32_t inv;
    uint32_t d;

    if (x < 0 || y < 0 || (uint32_t)x >= g_layer_w ||
        (uint32_t)y >= g_layer_h || alpha == 0)
        return;
    if (alpha > 255)
        alpha = 255;
    sr = ((color >> 16) & 0xFFu) * alpha / 255u;
    sg = ((color >> 8) & 0xFFu) * alpha / 255u;
    sb = (color & 0xFFu) * alpha / 255u;
    p = &g_layer_px[(unsigned long)y * g_layer_w + (uint32_t)x];
    if (alpha == 255)
    {
        *p = 0xFF000000u | (sr << 16) | (sg << 8) | sb;
        return;
    }
    d = *p;
    if ((d >> 24) == 0)
    {
        *p = (alpha << 24) | (sr << 16) | (sg << 8) | sb;
        return;
    }
    inv = 255u - alpha;
    {
        uint32_t dr = ((d >> 16) & 0xFFu) * inv / 255u + sr;
        uint32_t dg = ((d >> 8) & 0xFFu) * inv / 255u + sg;
        uint32_t db = (d & 0xFFu) * inv / 255u + sb;
        uint32_t da = (d >> 24) * inv / 255u + alpha;

        *p = (da << 24) | (dr << 16) | (dg << 8) | db;
    }
}

static int cbit(int px, int py, int w, int h, int r)
{
    int left = px < r;
    int right = px >= w - r;
    int top = py < r;
    int bottom = py >= h - r;

    if (r == 0 || !(left || right) || !(top || bottom))
        return 0;
    if (top && left)
        return COMP_ROUND_TL;
    if (top && right)
        return COMP_ROUND_TR;
    if (bottom && left)
        return COMP_ROUND_BL;
    return COMP_ROUND_BR;
}

static uint32_t ccov(int px, int py, int w, int h, int r, int bit)
{
    int cx = 0;
    int cy = 0;
    int64_t rr = (int64_t)8 * r;
    int sx;
    int sy;
    uint32_t cov = 0;

    if (bit == COMP_ROUND_TL)
    {
        cx = r;
        cy = r;
    }
    else if (bit == COMP_ROUND_TR)
    {
        cx = w - r;
        cy = r;
    }
    else if (bit == COMP_ROUND_BL)
    {
        cx = r;
        cy = h - r;
    }
    else if (bit == COMP_ROUND_BR)
    {
        cx = w - r;
        cy = h - r;
    }
    for (sy = 0; sy < 4; sy++)
    {
        for (sx = 0; sx < 4; sx++)
        {
            int64_t fx = (int64_t)px * 8 + 2 * sx + 1;
            int64_t fy = (int64_t)py * 8 + 2 * sy + 1;
            int64_t dx = fx - (int64_t)cx * 8;
            int64_t dy = fy - (int64_t)cy * 8;

            if (dx * dx + dy * dy <= rr * rr)
                cov++;
        }
    }
    return cov;
}

static void fill_round(int x, int y, int w, int h, uint32_t radius,
                       uint32_t color, uint32_t alpha)
{
    int lx0 = x - (int)g_layer_x;
    int ly0 = y - (int)g_layer_y;
    int lx1 = lx0 + w;
    int ly1 = ly0 + h;
    int r = (int)radius;
    int cx0 = lx0 < 0 ? 0 : lx0;
    int cy0 = ly0 < 0 ? 0 : ly0;
    int cx1 = lx1 > (int)g_layer_w ? (int)g_layer_w : lx1;
    int cy1 = ly1 > (int)g_layer_h ? (int)g_layer_h : ly1;
    int i;
    int j;

    if (w <= 0 || h <= 0)
        return;
    if ((uint64_t)r * 2u > (uint32_t)w)
        r = w / 2;
    if ((uint64_t)r * 2u > (uint32_t)h)
        r = h / 2;
    for (j = cy0; j < cy1; j++)
    {
        for (i = cx0; i < cx1; i++)
        {
            int rx = i - lx0;
            int ry = j - ly0;
            int bit = cbit(rx, ry, w, h, r);
            uint32_t cov = bit ? ccov(rx, ry, w, h, r, bit) : 16u;

            if (cov)
                lpx_blend(i, j, color, alpha * cov / 16u);
        }
    }
}

static void draw_text(int x, int y, const char *s, uint32_t fg)
{
    const uint8_t *p = (const uint8_t *)s;
    unsigned long len = 0;
    unsigned long i = 0;
    uint32_t dx = 0;
    uint32_t ch = COMP_FONT_H * g_compositor.renderer.scale;

    if (p == NULL)
        return;
    while (p[len] != '\0')
        len++;
    while (i < len)
    {
        uint32_t cp;
        unsigned long nb;
        int cells = 1;
        const uint8_t *a;
        uint32_t cw;
        uint32_t r;
        uint32_t c;

        if (tfont_utf8(p + i, len - i, &cp, &nb) != 0)
        {
            cp = '?';
            nb = 1;
        }
        a = tfont_glyph_cp(cp, g_compositor.renderer.scale, &cells);
        if (a == NULL)
        {
            log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
            g_compositor.fatal(&g_compositor, "font: glyph unavailable");
        }
        if (cells < 1)
            cells = 1;
        if (cells > 2)
            cells = 2;
        cw = (uint32_t)cells * COMP_FONT_W * g_compositor.renderer.scale;
        for (r = 0; r < ch; r++)
        {
            int ly = y - (int)g_layer_y + (int)r;

            if (ly < 0 || (uint32_t)ly >= g_layer_h)
                continue;
            for (c = 0; c < cw; c++)
            {
                uint32_t av = a[(unsigned long)r * cw + c];
                int lx = x - (int)g_layer_x + (int)dx + (int)c;

                if (av)
                    lpx_blend(lx, ly, fg, av);
            }
        }
        dx += cw;
        i += nb;
    }
}

static uint32_t raw_text_w(const char *s, int n)
{
    unsigned long i = 0;
    uint32_t dx = 0;

    while (i < (unsigned long)n && s[i] != '\0')
    {
        uint32_t cp;
        unsigned long nb;
        int cells = 1;

        if (tfont_utf8((const uint8_t *)s + i, (unsigned long)n - i, &cp,
                       &nb) != 0)
        {
            cp = '?';
            nb = 1;
        }
        if (tfont_glyph_cp(cp, g_compositor.renderer.scale, &cells) == NULL)
        {
            log_failure("FONT", "glyph U+%x unavailable, halting\n", cp);
            g_compositor.fatal(&g_compositor, "font: glyph unavailable");
        }
        if (cells < 1)
            cells = 1;
        if (cells > 2)
            cells = 2;
        dx += (uint32_t)cells * COMP_FONT_W * g_compositor.renderer.scale;
        i += nb;
    }
    return dx;
}

static void bar_rect(comp_rect_t *r)
{
    int s = sscale();
    uint32_t bh = g_compositor.taskbar.height(&g_compositor.taskbar);
    uint32_t work_h = g_compositor.renderer.height > bh ? g_compositor.renderer.height - bh : g_compositor.renderer.height;
    uint32_t h = IME_BAR_H * (uint32_t)s;
    uint32_t w;
    uint32_t pre_w = raw_text_w(g_buf, g_buf_len);
    uint32_t body_w = 0;
    int i;

    if (g_ncand > 0)
    {
        for (i = 0; i < g_ncand; i++)
        {
            uint32_t cw = raw_text_w(g_cands[i], (int)strlen(g_cands[i]));

            body_w += 4u * (uint32_t)s + (uint32_t)COMP_FONT_W * g_compositor.renderer.scale +
                      4u * (uint32_t)s + cw + 4u * (uint32_t)s;
            if (i + 1 < g_ncand)
                body_w += 4u * (uint32_t)s;
        }
    }
    else
    {
        const char *hint = comp_tr(STR_IME_NO_MATCH);

        body_w = raw_text_w(hint, (int)strlen(hint));
    }
    w = 2u * IME_PAD * (uint32_t)s + pre_w + 10u * (uint32_t)s + body_w;
    if (w > g_compositor.renderer.width)
        w = g_compositor.renderer.width;
    if (w < 60u * (uint32_t)s && g_compositor.renderer.width >= 60u * (uint32_t)s)
        w = 60u * (uint32_t)s;
    r->w = w;
    r->h = h;
    r->x = g_compositor.renderer.width > w ? (g_compositor.renderer.width - w) / 2u : 0u;
    r->y = work_h > h + 8u * (uint32_t)s ? work_h - h - 8u * (uint32_t)s
                                          : 0u;
}

static void rebuild_layer(void)
{
    int s = sscale();
    comp_rect_t p;
    uint32_t fh = COMP_FONT_H * g_compositor.renderer.scale;
    uint32_t pre_w;
    int ty;
    int x;
    int i;
    size_t need;

    g_layer_valid = 0;
    if (!g_composing || g_buf_len <= 0)
        return;
    bar_rect(&p);
    if (p.w < 8 || p.h < 8)
        return;
    g_layer_x = p.x;
    g_layer_y = p.y;
    g_layer_w = p.w;
    g_layer_h = p.h;
    need = (size_t)p.w * (size_t)p.h;
    if (need > g_layer_cap)
    {
        uint32_t *np = (uint32_t *)malloc(need * sizeof(uint32_t));

        if (np == NULL)
            return;
        free(g_layer_px);
        g_layer_px = np;
        g_layer_cap = need;
    }
    memset(g_layer_px, 0, need * sizeof(uint32_t));

    fill_round((int)p.x, (int)p.y, (int)p.w, (int)p.h,
               IME_RADIUS * (uint32_t)s, 0x00484848u, 255);
    if (p.w > 2u * (uint32_t)s && p.h > 2u * (uint32_t)s)
        fill_round((int)p.x + s, (int)p.y + s, (int)p.w - 2 * s,
                   (int)p.h - 2 * s,
                   IME_RADIUS > 1u ? (IME_RADIUS - 1u) * (uint32_t)s : 0u,
                   0x00232323u, 255);

    ty = (int)p.y + (int)((p.h > fh ? (p.h - fh) / 2u : 0u));
    x = (int)p.x + (int)(IME_PAD * (uint32_t)s);
    draw_text(x, ty, g_buf, 0x00FFFFFFu);
    pre_w = raw_text_w(g_buf, g_buf_len);
    x += (int)pre_w;
    fill_round(x + 5 * s, (int)p.y + 7 * s, s > 0 ? s : 1,
               (int)p.h - 14 * s, 0, 0x00505050u, 255);
    x += 10 * s;

    if (g_ncand <= 0)
    {
        draw_text(x, ty, comp_tr(STR_IME_NO_MATCH), 0x008A8A8Au);
    }
    else
    {
        for (i = 0; i < g_ncand; i++)
        {
            const char *cand = g_cands[i];
            uint32_t cw = raw_text_w(cand, (int)strlen(cand));
            int item_w = (int)((12u * (uint32_t)s) +
                               (uint32_t)COMP_FONT_W * g_compositor.renderer.scale + cw);
            int ix = x + 4 * s;
            char idx[2];

            if (i == g_sel)
                fill_round(x, (int)p.y + 4 * s, item_w,
                           (int)p.h - 8 * s, 4u * (uint32_t)s,
                           0x003A6E96u, 255);
            idx[0] = (char)('1' + i);
            idx[1] = '\0';
            draw_text(ix, ty, idx,
                      i == g_sel ? 0x00FFFFFFu : 0x008A8A8Au);
            draw_text(ix + (int)((8u + 4u) * (uint32_t)s), ty, cand,
                      i == g_sel ? 0x00FFFFFFu : 0x00E0E0E0u);
            x += item_w + 4 * s;
        }
    }
    g_layer_valid = 1;
}

static void rebuild_candidates(void)
{
    int plen;
    int found = 0;

    g_ncand = 0;
    g_sel = 0;
    g_prefix_len = 0;
    if (g_buf_len <= 0)
    {
        g_composing = 0;
        g_layer_valid = 0;
        g_compositor.renderer.dirty = 1;
        return;
    }
    g_composing = 1;
    for (plen = g_buf_len; plen >= 1; plen--)
    {
        ime_seg_t seg;

        if (!seg_rec(g_buf, plen, 0, &seg, 0))
            continue;
        g_prefix_len = plen;
        add_phrases(g_buf, plen);
        if (seg.count == 1)
            add_single_chars(g_syls[seg.syl[0]].chars);
        else
        {
            char out[IME_CAND_BYTES];

            combo_rec(&seg, 0, out, 0);
        }
        if (g_ncand > 0)
        {
            found = 1;
            break;
        }
    }
    if (!found)
        g_prefix_len = 0;
    rebuild_layer();
    g_compositor.renderer.dirty = 1;
}

static void clear_composition(void)
{
    if (g_buf_len == 0 && !g_layer_valid && !g_composing)
        return;
    g_buf_len = 0;
    g_buf[0] = '\0';
    g_ncand = 0;
    g_sel = 0;
    g_prefix_len = 0;
    g_composing = 0;
    g_layer_valid = 0;
    g_compositor.renderer.dirty = 1;
}

static void deliver_utf8(const char *s)
{
    unsigned long len = strlen(s);
    unsigned long pos = 0;

    if (g_compositor.startmenu.active(&g_compositor.startmenu))
    {
        while (pos < len)
        {
            uint32_t cp;
            unsigned long nb = input_utf8_decode(s + pos, len - pos, &cp);

            pos += nb;
            if (cp >= 0x20u)
                (void)g_compositor.startmenu.text_cp(&g_compositor.startmenu, cp);
        }
        return;
    }
    if (g_compositor.desktop.rename_active(&g_compositor.desktop))
    {
        while (pos < len)
        {
            uint32_t cp;
            unsigned long nb = input_utf8_decode(s + pos, len - pos, &cp);

            pos += nb;
            if (cp >= 0x20u)
                (void)g_compositor.desktop.rename_text_cp(&g_compositor.desktop, cp);
        }
        repaint_desktop_icons();
        return;
    }
    if (g_compositor.desktop.focused_window != NULL)
    {
        input_event_t evs[24];
        int n = 0;

        while (pos < len && n < 24)
        {
            uint32_t cp;
            unsigned long nb = input_utf8_decode(s + pos, len - pos, &cp);

            pos += nb;
            if (cp < 0x20u)
                continue;
            evs[n].time_ms = g_compositor.desktop.now_ms;
            evs[n].type = INPUT_EV_TEXT;
            evs[n].code = 0;
            evs[n].value = (int32_t)cp;
            n++;
        }
        if (n > 0 && forward_events(g_compositor.desktop.focused_window, evs, n) != 0)
        {
            cs_window_t *fw = g_compositor.desktop.focused_window;

            win_teardown(fw, "evt write");
            g_compositor.desktop.refocus_top(&g_compositor.desktop);
            layout_changed();
        }
    }
}

static void commit_selected(void)
{
    char chosen[IME_CAND_BYTES];
    int consume;

    if (g_ncand <= 0 || g_sel < 0 || g_sel >= g_ncand)
        return;
    strncpy(chosen, g_cands[g_sel], sizeof(chosen) - 1);
    chosen[sizeof(chosen) - 1] = '\0';
    consume = g_prefix_len > 0 ? g_prefix_len : g_buf_len;
    if (consume > g_buf_len)
        consume = g_buf_len;
    deliver_utf8(chosen);
    memmove(g_buf, g_buf + consume, (size_t)(g_buf_len - consume + 1));
    g_buf_len -= consume;
    g_sel = 0;
    if (g_buf_len > 0)
        rebuild_candidates();
    else
        clear_composition();
}

static void commit_raw(void)
{
    char raw[IME_MAX_BUF + 1];

    if (g_buf_len <= 0)
    {
        clear_composition();
        return;
    }
    memcpy(raw, g_buf, (size_t)g_buf_len);
    raw[g_buf_len] = '\0';
    deliver_utf8(raw);
    clear_composition();
}

void ime_init(int active)
{
    g_active = active ? 1 : 0;
    g_composing = 0;
    g_buf_len = 0;
    g_buf[0] = '\0';
    g_ncand = 0;
    g_sel = 0;
    g_prefix_len = 0;
    g_layer_valid = 0;
}

int ime_active(void)
{
    return g_active;
}

int ime_composing(void)
{
    return g_composing;
}

void ime_cancel_composition(void)
{
    clear_composition();
}

void ime_toggle(void)
{
    if (g_active)
    {
        g_active = 0;
        clear_composition();
    }
    else
    {
        g_active = 1;
    }
}

int ime_on_key(uint16_t code, int value)
{
    if (code == INPUT_KEY_LEFTSHIFT || code == INPUT_KEY_RIGHTSHIFT)
    {
        g_shift = value ? 1 : 0;
        return 0;
    }
    if (code == INPUT_KEY_LEFTCTRL || code == INPUT_KEY_RIGHTCTRL ||
        code == INPUT_KEY_LEFTALT || code == INPUT_KEY_RIGHTALT)
        return 0;
    if (!g_active)
        return 0;
    if (value != INPUT_KEY_PRESS)
        return g_composing ? 1 : 0;

    if (g_composing)
    {
        if (code >= INPUT_KEY_1 && code <= INPUT_KEY_9)
        {
            int idx = (int)code - INPUT_KEY_1;

            if (idx < g_ncand)
            {
                g_sel = idx;
                commit_selected();
            }
            return 1;
        }
        if (code == INPUT_KEY_BACKSPACE)
        {
            if (g_buf_len > 0)
            {
                g_buf_len--;
                g_buf[g_buf_len] = '\0';
            }
            if (g_buf_len > 0)
                rebuild_candidates();
            else
                clear_composition();
            return 1;
        }
        if (code == INPUT_KEY_SPACE)
        {
            if (g_ncand > 0)
                commit_selected();
            else
                commit_raw();
            return 1;
        }
        if (code == INPUT_KEY_ENTER)
        {
            commit_raw();
            return 1;
        }
        if (code == INPUT_KEY_ESC)
        {
            clear_composition();
            return 1;
        }
        if (code == INPUT_KEY_LEFT || code == INPUT_KEY_UP)
        {
            if (g_ncand > 0)
            {
                g_sel = (g_sel + g_ncand - 1) % g_ncand;
                rebuild_layer();
                g_compositor.renderer.dirty = 1;
            }
            return 1;
        }
        if (code == INPUT_KEY_RIGHT || code == INPUT_KEY_DOWN)
        {
            if (g_ncand > 0)
            {
                g_sel = (g_sel + 1) % g_ncand;
                rebuild_layer();
                g_compositor.renderer.dirty = 1;
            }
            return 1;
        }
    }
    {
        char ch = input_key_to_ascii(code);

        if (ch >= 'A' && ch <= 'Z')
            ch = (char)(ch - 'A' + 'a');
        if (ch >= 'a' && ch <= 'z')
        {
            if (g_buf_len < IME_MAX_BUF)
            {
                g_buf[g_buf_len++] = ch;
                g_buf[g_buf_len] = '\0';
                g_composing = 1;
                rebuild_candidates();
            }
            return 1;
        }
    }
    if (g_composing)
    {
        char p = input_key_to_ascii_shift(code, g_shift);

        if (p >= 0x20 && p <= 0x7E)
        {
            if (g_ncand > 0)
                commit_selected();
            else
                commit_raw();
            return 0;
        }
        return 1;
    }
    return 0;
}

int ime_bounds(comp_rect_t *r)
{
    if (r == NULL || !g_composing || !g_layer_valid || g_layer_px == NULL)
        return 0;
    r->x = g_layer_x;
    r->y = g_layer_y;
    r->w = g_layer_w;
    r->h = g_layer_h;
    return 1;
}

void ime_draw_overlay(uint32_t *dst, uint32_t stride, uint32_t width,
                      uint32_t height)
{
    uint32_t i;
    uint32_t j;

    if (dst == NULL || !g_composing || !g_layer_valid || g_layer_px == NULL)
        return;
    for (j = 0; j < g_layer_h; j++)
    {
        uint32_t sy = g_layer_y + j;
        unsigned long doff;
        unsigned long soff;

        if (sy >= height)
            continue;
        doff = (unsigned long)sy * stride + g_layer_x;
        soff = (unsigned long)j * g_layer_w;
        for (i = 0; i < g_layer_w; i++)
        {
            uint32_t sx = g_layer_x + i;
            uint32_t sp;
            uint32_t sa;
            uint32_t d;

            if (sx >= width)
                break;
            sp = g_layer_px[soff + i];
            sa = sp >> 24;
            if (sa == 0)
                continue;
            if (sa == 255)
            {
                dst[doff + i] = sp & 0x00FFFFFFu;
                continue;
            }
            d = dst[doff + i];
            {
                uint32_t inv = 255u - sa;
                uint32_t r = ((sp >> 16) & 0xFFu) +
                             (((d >> 16) & 0xFFu) * inv + 127u) / 255u;
                uint32_t g = ((sp >> 8) & 0xFFu) +
                             (((d >> 8) & 0xFFu) * inv + 127u) / 255u;
                uint32_t b = (sp & 0xFFu) +
                             ((d & 0xFFu) * inv + 127u) / 255u;

                if (r > 255)
                    r = 255;
                if (g > 255)
                    g = 255;
                if (b > 255)
                    b = 255;
                dst[doff + i] = (r << 16) | (g << 8) | b;
            }
        }
    }
}
