#include <algorithm>
#include <cstdio>
#include <string>
int main() {
    std::string text = "path/to/item/";
    for(int i=0;i<18;i++) text += text;
    long long sum=0;
    for(int i=0;i<24;i++){
        auto changed=text;
        std::replace(changed.begin(),changed.end(),'/','.');
        sum += changed[i]+changed.size();
    }
    std::printf("%lld\n",sum);
}
