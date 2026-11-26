#pragma once
namespace ring34 {
inline int index(int start,int offset,int capacity){return (start+offset)%capacity;}
inline int contiguous(int start,int n,int capacity){int left=capacity-start;return n<left?n:left;}
}
