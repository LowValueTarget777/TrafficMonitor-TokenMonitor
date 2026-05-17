#include "pch.h"

#include "TextDisplayItem.h"

CTextDisplayItem::CTextDisplayItem(
    std::wstring item_name,
    std::wstring item_id,
    std::wstring label_text,
    std::wstring sample_text)
    : item_name_(std::move(item_name))
    , item_id_(std::move(item_id))
    , label_text_(std::move(label_text))
    , sample_text_(std::move(sample_text))
    , value_text_(L"--")
{
}

void CTextDisplayItem::SetEnabled(bool enabled)
{
    enabled_ = enabled;
}

void CTextDisplayItem::SetLabelText(const std::wstring& label_text)
{
    label_text_ = label_text;
}

void CTextDisplayItem::SetValueText(const std::wstring& value_text)
{
    value_text_ = value_text;
}

const wchar_t* CTextDisplayItem::GetItemName() const
{
    return item_name_.c_str();
}

const wchar_t* CTextDisplayItem::GetItemId() const
{
    return item_id_.c_str();
}

const wchar_t* CTextDisplayItem::GetItemLableText() const
{
    return enabled_ ? label_text_.c_str() : L"";
}

const wchar_t* CTextDisplayItem::GetItemValueText() const
{
    return enabled_ ? value_text_.c_str() : L"";
}

const wchar_t* CTextDisplayItem::GetItemValueSampleText() const
{
    return sample_text_.c_str();
}
