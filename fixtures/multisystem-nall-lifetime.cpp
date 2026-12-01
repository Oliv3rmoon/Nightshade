// SPDX-FileCopyrightText: Copyright 2026 Oliv3rmoon
// SPDX-License-Identifier: GPL-3.0-or-later
#include <nall/platform.hpp>
#include <nall/vector.hpp>
#include <cassert>
#include <iostream>
struct Value {
    static inline int alive=0;
    int value=0;
    Value() { ++alive; }
    Value(const Value& other) : value(other.value) { ++alive; }
    Value(Value&& other) : value(other.value) { ++alive; }
    ~Value() { --alive; }
};
int main() {
    {
        nall::vector<Value> first, second;
        first.resize(4); second.resize(3); assert(Value::alive==7);
        first[0].value=42;
        second=first; assert(Value::alive==8 && second.size()==4 && second[0].value==42);
        second=std::move(first); assert(Value::alive==4 && first.size()==0 && second[0].value==42);
        second=second; assert(Value::alive==4 && second[0].value==42);
        second={}; assert(Value::alive==0);
    }
    assert(Value::alive==0);
    std::cout << "PASS: nall vector copy/move assignment releases prior elements and retains new ownership\n";
}
